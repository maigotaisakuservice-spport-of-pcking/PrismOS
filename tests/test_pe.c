/* PrismOS — PE ローダーと Win32 サブセットのホストテスト。
 *
 * 合成した PE (hello-pe.exe と同じ配置) を pe_parse に
 * 読ませ、インポート表と対応判定を確かめる。振り分けは
 * 偽の文脈 (出力バッファ + アリーナ) で GetStdHandle /
 * WriteFile / CreateFileA / ReadFile / CloseHandle /
 * HeapAlloc / ExitProcess を確かめる。 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "compat.h"
#include "pe.h"
#include "vfs.h"

static int checks = 0;
static int failures = 0;

static void check(int cond, const char *name) {
    checks++;
    if (!cond) {
        failures++;
        printf("FAIL: %s\n", name);
    }
}

/* ---- 合成 PE (build-pe-guest.py と同じ配置) ---- */

static void put16(uint8_t *d, size_t off, uint16_t v) {
    d[off] = (uint8_t)v;
    d[off + 1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *d, size_t off, uint32_t v) {
    d[off] = (uint8_t)v;
    d[off + 1] = (uint8_t)(v >> 8);
    d[off + 2] = (uint8_t)(v >> 16);
    d[off + 3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *d, size_t off, uint64_t v) {
    put32(d, off, (uint32_t)v);
    put32(d, off + 4, (uint32_t)(v >> 32));
}

static const char *const NAMES[6] = {
    "GetStdHandle", "WriteFile",   "ExitProcess",
    "CreateFileA",  "ReadFile",    "CloseHandle",
};

static size_t build_pe(uint8_t *d, int with_bad_import) {
    memset(d, 0, 2048);
    d[0] = 'M';
    d[1] = 'Z';
    put32(d, 0x3C, 0x80);
    size_t nt = 0x80;
    memcpy(d + nt, "PE\0\0", 4);
    put16(d, nt + 4, 0x8664);  /* machine */
    put16(d, nt + 6, 2);       /* sections */
    put16(d, nt + 20, 240);    /* optional size */
    size_t opt = nt + 24;
    put16(d, opt, 0x20B);
    put32(d, opt + 16, 0x1000);                /* entry */
    put64(d, opt + 24, 0x140000000ULL);        /* image base */
    put32(d, opt + 32, 0x1000);
    put32(d, opt + 36, 0x200);
    put32(d, opt + 56, 0x3000);                /* size of image */
    put32(d, opt + 60, 0x200);                 /* size of headers */
    put16(d, opt + 68, 3);                     /* console */
    put32(d, opt + 108, 16);
    put32(d, opt + 112 + 8, 0x2000);           /* import dir */
    put32(d, opt + 112 + 12, 40);
    size_t sec = opt + 240;
    memcpy(d + sec, ".text", 5);
    put32(d, sec + 8, 0x10);
    put32(d, sec + 12, 0x1000);
    put32(d, sec + 16, 0x200);
    put32(d, sec + 20, 0x200);
    put32(d, sec + 36, 0x60000020);
    memcpy(d + sec + 40, ".idata", 6);
    put32(d, sec + 40 + 8, 0x220);
    put32(d, sec + 40 + 12, 0x2000);
    put32(d, sec + 40 + 16, 0x400);
    put32(d, sec + 40 + 20, 0x400);
    put32(d, sec + 40 + 36, 0xC0000040);
    /* .idata の中身 (ファイルオフセット 0x400 = RVA 0x2000) */
    size_t id = 0x400;
    put32(d, id + 0, 0x2040);      /* ILT */
    put32(d, id + 12, 0x21A0);     /* DLL 名 */
    put32(d, id + 16, 0x2080);     /* IAT */
    for (int i = 0; i < 6; i++) {
        uint32_t name_rva = 0x20C0 + (uint32_t)i * 0x20;
        put64(d, id + 0x40 + (size_t)i * 8, name_rva);
        put64(d, id + 0x80 + (size_t)i * 8, name_rva);
        const char *nm = (with_bad_import && i == 5)
                             ? "LoadIconA"
                             : NAMES[i];
        memcpy(d + id + 0xC0 + (size_t)i * 0x20 + 2, nm,
               strlen(nm) + 1);
    }
    memcpy(d + id + 0x1A0, "KERNEL32.dll", 13);
    return 2048;
}

/* ---- 偽の文脈 ---- */

static char g_out[4096];
static size_t g_out_len;

static void fake_write_out(const char *data, size_t len) {
    if (g_out_len + len < sizeof(g_out)) {
        memcpy(g_out + g_out_len, data, len);
        g_out_len += len;
    }
    g_out[g_out_len] = '\0';
}

static int fake_read_in(char *buf, size_t len) {
    (void)buf;
    (void)len;
    return 0;
}

static uint64_t fake_unix_time(void) {
    /* 2023-11-14 22:13:20 UTC (火曜)。 */
    return 1700000000ULL;
}

/* 段階 7 のタイマー検証用: テストが進める偽の tick。 */
static uint32_t g_fake_tick;
static uint32_t fake_tick_ms(void) {
    return g_fake_tick;
}

static void fake_log(uint64_t nr) {
    (void)nr;
}

static const compat_io g_io = {.write_out = fake_write_out,
                               .read_in = fake_read_in,
                               .log_unsupported = fake_log,
                               .ext = NULL};

/* ---- GUI 用の偽の描画フック (記録する) ---- */

static int fake_fills;
static uint32_t last_fill[5];
static uint32_t fill_hist[8192][5];
static int fill_hist_n;
static int fake_texts;
static char last_text[64];
static uint32_t last_text_xy[2];
static int fake_flushes;

static int fake_fb_fill(uint32_t x, uint32_t y, uint32_t w,
                        uint32_t h, uint32_t rgb) {
    fake_fills++;
    last_fill[0] = x;
    last_fill[1] = y;
    last_fill[2] = w;
    last_fill[3] = h;
    last_fill[4] = rgb;
    if (fill_hist_n < 8192) {
        memcpy(fill_hist[fill_hist_n], last_fill, sizeof(last_fill));
        fill_hist_n++;
    }
    return 0;
}

static int fill_seen(uint32_t x, uint32_t y, uint32_t w, uint32_t h,
                     uint32_t rgb) {
    for (int i = 0; i < fill_hist_n; i++) {
        if (fill_hist[i][0] == x && fill_hist[i][1] == y &&
            fill_hist[i][2] == w && fill_hist[i][3] == h &&
            fill_hist[i][4] == rgb) {
            return 1;
        }
    }
    return 0;
}

/* 点 (x, y) を色 rgb で塗った記録があるか (段階 6 の
 * 遮蔽クリップ検証用)。 */
static int fill_covers(uint32_t x, uint32_t y, uint32_t rgb) {
    for (int i = 0; i < fill_hist_n; i++) {
        if (fill_hist[i][4] != rgb) {
            continue;
        }
        if (x >= fill_hist[i][0] &&
            x < fill_hist[i][0] + fill_hist[i][2] &&
            y >= fill_hist[i][1] &&
            y < fill_hist[i][1] + fill_hist[i][3]) {
            return 1;
        }
    }
    return 0;
}

static char first_text[64];
static uint32_t first_text_xy[2];

static int fake_fb_text(uint32_t x, uint32_t y, const char *s,
                        uint32_t rgb) {
    (void)rgb;
    if (fake_texts == 0) {
        first_text_xy[0] = x;
        first_text_xy[1] = y;
        size_t n0 = strlen(s);
        if (n0 >= sizeof(first_text)) {
            n0 = sizeof(first_text) - 1;
        }
        memcpy(first_text, s, n0);
        first_text[n0] = '\0';
    }
    fake_texts++;
    last_text_xy[0] = x;
    last_text_xy[1] = y;
    size_t n = strlen(s);
    if (n >= sizeof(last_text)) {
        n = sizeof(last_text) - 1;
    }
    memcpy(last_text, s, n);
    last_text[n] = '\0';
    return 0;
}

/* AA テキストの記録 (段階 6 のフォント検証用)。 */
static int fake_aa_calls;
static int32_t fake_aa_px;
static int fake_aa_bold;
static uint32_t fake_aa_xy[2];
static char fake_aa_text[64];

static int fake_fb_text_aa(uint32_t x, uint32_t y, const char *s,
                           uint32_t rgb, int32_t px, int bold) {
    (void)rgb;
    fake_aa_calls++;
    fake_aa_px = px;
    fake_aa_bold = bold;
    fake_aa_xy[0] = x;
    fake_aa_xy[1] = y;
    size_t n = strlen(s);
    if (n >= sizeof(fake_aa_text)) {
        n = sizeof(fake_aa_text) - 1;
    }
    memcpy(fake_aa_text, s, n);
    fake_aa_text[n] = '\0';
    return 0;
}

static int fake_fb_flush(void) {
    fake_flushes++;
    return 0;
}

static int fake_fb_get_pixel(uint32_t x, uint32_t y,
                             uint32_t *rgb_out) {
    (void)x;
    (void)y;
    *rgb_out = 0xAABBCC;
    return 0;
}

static const compat_ext_io g_fake_ext = {
    .fb_fill = fake_fb_fill,
    .fb_text = fake_fb_text,
    .fb_text_aa = fake_fb_text_aa,
    .fb_flush = fake_fb_flush,
    .fb_get_pixel = fake_fb_get_pixel,
};

static const compat_io g_gui_io = {.write_out = fake_write_out,
                                   .read_in = fake_read_in,
                                   .log_unsupported = fake_log,
                                   .ext = &g_fake_ext};

/* ゲストのメモリに見立てるアリーナ。 */
static uint8_t arena[64 * 1024];

static compat_regs *frame_regs(uint64_t frame[24], uint64_t nr) {
    memset(frame, 0, 24 * 8);
    compat_regs *r = (compat_regs *)frame;
    r->rax = nr;
    /* ゲートの保存並び: [18] がゲスト RSP。スタック引数の
     * 置き場 (アリーナ内) を指しておく。 */
    frame[18] = (uint64_t)(uintptr_t)(arena + 32768);
    return r;
}

/* アプリ窓を作る定型 (段階 6 のテスト用)。
 * NCCREATE → CREATE の yield を捌いて hwnd を返す。
 * クラス名は "TestWin" (arena+8400) 固定。 */
static uint64_t create_app_window(uint64_t frame[24],
                                  uint64_t *sargs, int gx, int gy,
                                  int gw, int gh) {
    memcpy(arena + 8400, "TestWin", 8);
    sargs[5] = (uint64_t)gx;
    sargs[6] = (uint64_t)gy;
    sargs[7] = (uint64_t)gw;
    sargs[8] = (uint64_t)gh;
    sargs[9] = 0;
    sargs[10] = 0;
    sargs[11] = 0;
    sargs[12] = 0;
    compat_regs *r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8400);
    r->r8 = (uint64_t)(uintptr_t)(arena + 8450);
    r->r9 = 0x10000000ULL; /* WS_VISIBLE */
    pe_win32_dispatch(1, r);
    uint64_t wp_addr;
    uint64_t cargs[4];
    pe_gui_call(&wp_addr, cargs);
    uint64_t hwnd = cargs[0];
    compat_regs *cr = frame_regs(frame, 30);
    cr->r10 = 1;
    pe_wndproc_returned(cr);
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    pe_gui_clear_pending();
    return hwnd;
}

/* アプリ窓を壊す定型 (WM_DESTROY の yield を捌く)。 */
static void destroy_app_window(uint64_t frame[24], uint64_t hwnd) {
    compat_regs *r = frame_regs(frame, 0x1000 + 12);
    r->rcx = hwnd;
    pe_win32_dispatch(12, r);
    compat_regs *cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    pe_gui_clear_pending();
}

/* 子コントロールを作る定型 (段階 8 のテスト用)。クラス名と
 * タイトルはアリーナの作業領域 (9100 / 9150) に置く。 */
static int64_t create_child(uint64_t frame[24], uint64_t *sargs,
                            uint64_t parent, const char *cls,
                            const char *title, uint32_t style,
                            int cx, int cy, int cw, int ch,
                            uint64_t id) {
    memcpy(arena + 9100, cls, strlen(cls) + 1);
    if (title != NULL) {
        memcpy(arena + 9150, title, strlen(title) + 1);
    }
    sargs[5] = (uint64_t)cx;
    sargs[6] = (uint64_t)cy;
    sargs[7] = (uint64_t)cw;
    sargs[8] = (uint64_t)ch;
    sargs[9] = parent;
    sargs[10] = id;
    sargs[11] = 0;
    sargs[12] = 0;
    compat_regs *r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9100);
    r->r8 = (title != NULL)
                ? (uint64_t)(uintptr_t)(arena + 9150)
                : 0;
    r->r9 = style;
    return pe_win32_dispatch(1, r);
}

/* SendMessageA の定型 (段階 10 のテスト用)。 */
static int64_t send_msg(uint64_t frame[24], uint64_t hwnd,
                        uint32_t msg, uint64_t wp, uint64_t lp) {
    compat_regs *r = frame_regs(frame, 0x1000 + 18);
    r->rcx = hwnd;
    r->rdx = msg;
    r->r8 = wp;
    r->r9 = lp;
    return pe_win32_dispatch(18, r);
}

/* 文字列をアリーナの作業領域へ置いて、そのアドレスを返す。 */
static uint64_t str_at(int off, const char *s) {
    memcpy(arena + off, s, strlen(s) + 1);
    return (uint64_t)(uintptr_t)(arena + off);
}

/* ---- ダイアログテンプレートを組む定型 (段階 9) ---- */

static uint8_t *tp16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
    return p + 2;
}

static uint8_t *tp32(uint8_t *p, uint32_t v) {
    p = tp16(p, (uint16_t)(v & 0xFFFF));
    return tp16(p, (uint16_t)(v >> 16));
}

static uint8_t *tpstr(uint8_t *p, const char *s) {
    while (*s != '\0') {
        p = tp16(p, (uint16_t)(uint8_t)*s);
        s++;
    }
    return tp16(p, 0);
}

/* 項目 1 つ (先頭から 4 バイト境界にそろえる)。
 * clsname が NULL なら定義アトム、あれば名前で書く。 */
static uint8_t *tp_item(uint8_t *base, uint8_t *p, uint32_t style,
                        int x, int y, int cx, int cy, uint16_t id,
                        uint16_t atom, const char *clsname,
                        const char *title) {
    while (((size_t)(p - base) & 3u) != 0) {
        *p++ = 0;
    }
    p = tp32(p, style);
    p = tp32(p, 0);
    p = tp16(p, (uint16_t)x);
    p = tp16(p, (uint16_t)y);
    p = tp16(p, (uint16_t)cx);
    p = tp16(p, (uint16_t)cy);
    p = tp16(p, id);
    if (clsname != NULL) {
        p = tpstr(p, clsname);
    } else {
        p = tp16(p, 0xFFFF);
        p = tp16(p, atom);
    }
    if (title != NULL) {
        p = tpstr(p, title);
    } else {
        p = tp16(p, 0);
    }
    return tp16(p, 0); /* 作成時データ: 長さ 0 */
}

/* ダイアログテンプレートを組む。
 * kind 0: DS_SETFONT 8pt、項目 4 (EDIT 101 / STATIC 100 /
 *         LISTBOX 102 / BUTTON 1)、(10,10) 100x60
 * kind 1: DLGTEMPLATEEX (失敗するはず)
 * kind 2: メニューが序数を指す (失敗するはず)
 * kind 3: 項目が登録クラス名 (失敗するはず)
 * kind 4: 項目が ComboBox アトム (段階 10 で成功する)
 * kind 5: フォント無し・項目無し、(0,0) 50x50
 * kind 6: 段階 10 用。EDIT 501 / COMBOBOX 502
 *         (DROPDOWNLIST) / BUTTON 1 (既定) / BUTTON 2、
 *         全て WS_TABSTOP 付き、(10,10) 100x60 */
static void build_dlg_tmpl(uint8_t *b, int kind) {
    memset(b, 0, 512);
    uint8_t *p = b;
    if (kind == 1) {
        p = tp16(p, 1);      /* dlgVer */
        p = tp16(p, 0xFFFF); /* 署名 */
        p = tp32(p, 0);
        p = tp32(p, 0);
        p = tp32(p, 0x90000040);
        p = tp16(p, 0);
        return;
    }
    int nofont = (kind == 5);
    uint32_t style = 0x90000000u | (nofont ? 0u : 0x40u);
    int cdit = (kind == 0 || kind == 6) ? 4
                                        : (kind == 5) ? 0 : 1;
    p = tp32(p, style);
    p = tp32(p, 0);
    p = tp16(p, (uint16_t)cdit);
    if (kind == 5) {
        p = tp16(p, 0);
        p = tp16(p, 0);
        p = tp16(p, 50);
        p = tp16(p, 50);
    } else {
        p = tp16(p, 10);
        p = tp16(p, 10);
        p = tp16(p, 100);
        p = tp16(p, 60);
    }
    if (kind == 2) {
        p = tp16(p, 0xFFFF); /* メニュー序数 */
        p = tp16(p, 5);
    } else {
        p = tp16(p, 0); /* メニュー無し */
    }
    p = tp16(p, 0); /* クラス無し (標準) */
    p = tpstr(p, "Dlg");
    if (!nofont) {
        p = tp16(p, 8); /* 8 ポイント */
        p = tpstr(p, "TestFace");
    }
    if (kind == 0) {
        p = tp_item(b, p, 0x50000000, 40, 5, 50, 9, 101, 0x81,
                    NULL, NULL);
        p = tp_item(b, p, 0x50000000, 5, 5, 30, 8, 100, 0x82,
                    NULL, "Name");
        p = tp_item(b, p, 0x50000001, 40, 20, 50, 25, 102,
                    0x83, NULL, NULL);
        p = tp_item(b, p, 0x50000000, 70, 50, 25, 8, 1, 0x80,
                    NULL, "OK");
    } else if (kind == 3) {
        p = tp_item(b, p, 0x50000000, 5, 5, 30, 8, 100, 0,
                    "TestWin", "X");
    } else if (kind == 4) {
        p = tp_item(b, p, 0x50000002, 5, 5, 30, 8, 100, 0x85,
                    NULL, "X");
    } else if (kind == 6) {
        /* 0x50010000 = 子 | 表示 | WS_TABSTOP */
        p = tp_item(b, p, 0x50010000, 40, 5, 50, 9, 501, 0x81,
                    NULL, NULL);
        p = tp_item(b, p, 0x50010003, 40, 20, 50, 25, 502,
                    0x85, NULL, NULL);
        p = tp_item(b, p, 0x50010001, 70, 50, 25, 8, 1, 0x80,
                    NULL, "OK");
        p = tp_item(b, p, 0x50010000, 40, 50, 25, 8, 2, 0x80,
                    NULL, "Cancel");
    }
}

/* ---- 拡大した Win32 API の名前表 (先頭 6 件は上の合成 PE と同じ) ---- */

static const char *const XNAMES[] = {
    "GetFileSize",    "SetFilePointer",   "GetFileAttributesA",
    "DeleteFileA",    "CopyFileA",        "MoveFileA",
    "GetCurrentDirectoryA", "SetCurrentDirectoryA",
    "GetEnvironmentVariableA", "SetEnvironmentVariableA",
    "GetModuleFileNameA", "GetModuleHandleA",
    "GetVersion",     "GetSystemTime",    "GetLocalTime",
    "GetConsoleMode", "SetConsoleMode",
    "GetConsoleScreenBufferInfo",
    "GetTempPathA",   "GetFullPathNameA",
    "FindFirstFileA", "FindNextFileA",    "FindClose",
    "SetLastError",   "GetLastError",
    "GetComputerNameA", "GetUserNameA",
    "GetSystemInfo",  "GetStartupInfoA",
    "GetCurrentThreadId",
    "WriteConsoleW",  "ReadConsoleW",
    "GetDiskFreeSpaceA",
    "lstrlenA",       "lstrcpyA",         "lstrcatA",
    "FormatMessageA",
};
#define XN ((int)(sizeof(XNAMES) / sizeof(XNAMES[0])))

static int xidx(const char *name) {
    for (int i = 0; i < XN; i++) {
        if (strcmp(XNAMES[i], name) == 0) {
            return 6 + i;
        }
    }
    return -1;
}

int main(void) {
    static uint8_t pe[2048];
    size_t len = build_pe(pe, 0);
    pe_info info;
    check(pe_parse(pe, len, &info) == 0, "synthetic PE parses");
    check(info.image_base == 0x140000000ULL, "image base read");
    check(info.entry_rva == 0x1000, "entry RVA read");
    check(info.subsystem == 3, "console subsystem read");
    check(info.section_count == 2, "two sections read");
    check(strcmp(info.sections[0].name, ".text") == 0,
          "section 0 is .text");
    check(info.import_count == 6, "six imports read");
    check(strcmp(info.imports[0].dll, "KERNEL32.dll") == 0,
          "import dll name read");
    check(strcmp(info.imports[1].func, "WriteFile") == 0,
          "import 1 is WriteFile");
    check(info.imports[3].iat_rva == 0x2098,
          "import 3 IAT RVA computed");
    for (int i = 0; i < 6; i++) {
        check(pe_import_supported(&info.imports[i]),
              "supported import recognised");
    }
    /* 対応外のインポートは弾く。 */
    static uint8_t pe2[2048];
    build_pe(pe2, 1);
    pe_info info2;
    check(pe_parse(pe2, len, &info2) == 0, "bad-import PE parses");
    check(!pe_import_supported(&info2.imports[5]),
          "LoadIconA is not supported");
    /* 段階 5 の対応表: メニュー API と COMDLG32 は対応、
     * 未実装のものは引き続き弾く。段階 6 でカーソルと
     * フォント作成が加わった。 */
    {
        pe_import imp;
        memset(&imp, 0, sizeof(imp));
        memcpy(imp.dll, "USER32.dll", 11);
        const char *const menu_apis[] = {
            "CreateMenu", "CreatePopupMenu", "AppendMenuA",
            "SetMenu", "GetMenu", "DestroyMenu", "DrawMenuBar",
            "TrackPopupMenu",
        };
        for (size_t k = 0;
             k < sizeof(menu_apis) / sizeof(menu_apis[0]); k++) {
            memset(imp.func, 0, sizeof(imp.func));
            memcpy(imp.func, menu_apis[k], strlen(menu_apis[k]) + 1);
            check(pe_import_supported(&imp),
                  "menu API recognised");
        }
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "LoadCursorA", 12);
        check(pe_import_supported(&imp),
              "LoadCursorA supported (stage 6)");
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "SetCursor", 10);
        check(pe_import_supported(&imp),
              "SetCursor supported (stage 6)");
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "LoadIconA", 10);
        check(!pe_import_supported(&imp),
              "LoadIconA still not supported");
        /* 段階 7: タイマー・クリップボード・窓配置。 */
        memcpy(imp.dll, "USER32.dll", 11);
        const char *const s7_apis[] = {
            "SetTimer", "KillTimer", "MoveWindow",
            "SetWindowPos", "OpenClipboard", "CloseClipboard",
            "EmptyClipboard", "SetClipboardData",
            "GetClipboardData", "IsClipboardFormatAvailable",
        };
        for (size_t k = 0;
             k < sizeof(s7_apis) / sizeof(s7_apis[0]); k++) {
            memset(imp.func, 0, sizeof(imp.func));
            memcpy(imp.func, s7_apis[k], strlen(s7_apis[k]) + 1);
            check(pe_import_supported(&imp),
                  "stage 7 API recognised");
        }
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "GetClipboardData", 17);
        memcpy(imp.dll, "KERNEL32.dll", 13);
        check(!pe_import_supported(&imp),
              "GetClipboardData under KERNEL32 not supported");
        /* 段階 8: スクロールバー・ダイアログ補助・
         * 有効化・小物。 */
        memcpy(imp.dll, "USER32.dll", 11);
        const char *const s8_apis[] = {
            "SetScrollRange", "GetScrollRange", "SetScrollPos",
            "GetScrollPos", "SetScrollInfo", "GetScrollInfo",
            "GetDlgItem", "SetDlgItemTextA", "GetDlgItemTextA",
            "SetDlgItemInt", "GetDlgItemInt", "EnableWindow",
            "IsWindowEnabled", "GetWindowTextLengthA",
            "IsWindowVisible", "GetParent", "GetWindow",
        };
        for (size_t k = 0;
             k < sizeof(s8_apis) / sizeof(s8_apis[0]); k++) {
            memset(imp.func, 0, sizeof(imp.func));
            memcpy(imp.func, s8_apis[k], strlen(s8_apis[k]) + 1);
            check(pe_import_supported(&imp),
                  "stage 8 API recognised");
        }
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "ScrollWindow", 13);
        check(!pe_import_supported(&imp),
              "ScrollWindow still not supported");
        /* 段階 9: ダイアログテンプレート。 */
        const char *const s9_apis[] = {
            "DialogBoxParamA", "DialogBoxIndirectParamA",
            "CreateDialogParamA", "CreateDialogIndirectParamA",
            "EndDialog",
        };
        for (size_t k = 0;
             k < sizeof(s9_apis) / sizeof(s9_apis[0]); k++) {
            memset(imp.func, 0, sizeof(imp.func));
            memcpy(imp.func, s9_apis[k], strlen(s9_apis[k]) + 1);
            check(pe_import_supported(&imp),
                  "stage 9 API recognised");
        }
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "DefDlgProcA", 12);
        check(pe_import_supported(&imp),
              "DefDlgProcA is supported (stage 10)");
        memset(imp.dll, 0, sizeof(imp.dll));
        memcpy(imp.dll, "GDI32.dll", 10);
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "CreateFontA", 12);
        check(pe_import_supported(&imp),
              "CreateFontA supported (stage 6)");
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "CreateFontIndirectA", 20);
        check(pe_import_supported(&imp),
              "CreateFontIndirectA supported (stage 6)");
        memset(imp.dll, 0, sizeof(imp.dll));
        memcpy(imp.dll, "COMDLG32.dll", 13);
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "GetOpenFileNameA", 17);
        check(pe_import_supported(&imp),
              "GetOpenFileNameA recognised");
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "GetSaveFileNameA", 17);
        check(pe_import_supported(&imp),
              "GetSaveFileNameA recognised");
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "PrintDlgA", 10);
        check(!pe_import_supported(&imp),
              "PrintDlgA is not supported");
        memset(imp.func, 0, sizeof(imp.func));
        memcpy(imp.func, "GetOpenFileNameA", 17);
        imp.by_ordinal = 1;
        check(!pe_import_supported(&imp),
              "ordinal imports are not supported");
    }
    /* 壊れた入力。 */
    pe[0] = 'X';
    check(pe_parse(pe, len, &info) == -1, "bad MZ rejected");
    pe[0] = 'M';
    check(pe_parse(pe, 100, &info) == -3, "truncated PE rejected");

    /* ペンテスト F2 の回帰テスト: ファイル長を超える
     * SizeOfHeaders と、合計が 32 ビットで巻き戻るセクション
     * 範囲を拒否する。 */
    {
        static uint8_t evil[2048];
        size_t elen = build_pe(evil, 0);
        size_t eopt = 0x80 + 24;
        put32(evil, eopt + 60, 0x3000); /* SizeOfHeaders > len */
        check(pe_parse(evil, elen, &info) == -3,
              "oversized SizeOfHeaders rejected");
        elen = build_pe(evil, 0);
        size_t esec = eopt + 240;
        put32(evil, esec + 16, 0x20);        /* raw_size */
        put32(evil, esec + 20, 0xFFFFFFF0u); /* raw_ptr: 合計が巻き戻る */
        check(pe_parse(evil, elen, &info) == -3,
              "wrapping section range rejected");
        elen = build_pe(evil, 0);
        put32(evil, 0x3C, 0xFFFFFFF8u); /* e_lfanew + 24 が巻き戻る */
        check(pe_parse(evil, elen, &info) != 0,
              "wrapping e_lfanew rejected");
        /* 細工していないものは引き続き受理する。 */
        elen = build_pe(evil, 0);
        check(pe_parse(evil, elen, &info) == 0,
              "clean PE still parses after crafted cases");
    }

    /* ---- 振り分け ---- */
    len = build_pe(pe, 0);
    check(pe_parse(pe, len, &info) == 0, "PE re-parsed for dispatch");
    vfs_set_allocator(malloc, free);
    vfs_init();
    compat_image img;
    memset(&img, 0, sizeof(img));
    img.seg_count = 1;
    img.seg_base[0] = arena;
    img.seg_vaddr[0] = (uint64_t)(uintptr_t)arena;
    img.seg_memsz[0] = sizeof(arena);
    img.brk_base = arena + 16384;
    img.brk_cur = (uint64_t)(uintptr_t)img.brk_base;
    compat_set_ranges(&img, arena + 32768, 4096);
    pe_io pio;
    memset(&pio, 0, sizeof(pio));
    pio.io = &g_io;
    pio.cmdline_va = (uint64_t)(uintptr_t)(arena + 40960);
    pe_set_context(&info, &pio, &img);
    compat_reset_state();
    g_out_len = 0;
    g_out[0] = '\0';

    uint64_t frame[24];
    /* GetStdHandle(-11) -> 1 */
    compat_regs *r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)-11;
    check(pe_win32_dispatch(0, r) == 1, "GetStdHandle(-11) is 1");
    /* WriteFile(1, "AB", 2, &written, NULL) */
    memcpy(arena + 1024, "AB", 2);
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    r->r8 = 2;
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(1, r) == 1, "WriteFile returns TRUE");
    check(strcmp(g_out, "AB") == 0, "WriteFile output captured");
    check(*(uint32_t *)(arena + 1040) == 2,
          "WriteFile wrote the byte count");
    /* CreateFileA("about.txt", GENERIC_READ, ..., OPEN_EXISTING) */
    memcpy(arena + 2048, "about.txt", 10);
    uint64_t *sargs = (uint64_t *)(uintptr_t)(arena + 32768);
    sargs[5] = 3; /* [rsp+40] = 第 5 引数 */
    sargs[6] = 0;
    sargs[7] = 0;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = (uint64_t)(uintptr_t)(arena + 2048);
    r->rdx = 0x80000000ULL;
    int64_t h = pe_win32_dispatch(3, r);
    check(h >= 0x100, "CreateFileA returns a handle");
    /* ReadFile(h, buf, 16, &n, NULL) -> "PrismOS is built" */
    r = frame_regs(frame, 0x1000 + 4);
    r->rcx = (uint64_t)h;
    r->rdx = (uint64_t)(uintptr_t)(arena + 3072);
    r->r8 = 16;
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(4, r) == 1, "ReadFile returns TRUE");
    check(memcmp(arena + 3072, "PrismOS is built", 16) == 0,
          "ReadFile got about.txt's head");
    check(*(uint32_t *)(arena + 1040) == 16,
          "ReadFile wrote the byte count");
    /* CloseHandle(h) */
    r = frame_regs(frame, 0x1000 + 5);
    r->rcx = (uint64_t)h;
    check(pe_win32_dispatch(5, r) == 1, "CloseHandle returns TRUE");
    /* HeapAlloc: brk から切り出され、2 回目は後ろに進む。 */
    pe_info hinfo = info;
    hinfo.import_count = 7;
    memset(hinfo.imports[6].dll, 0, sizeof(hinfo.imports[6].dll));
    memcpy(hinfo.imports[6].dll, "KERNEL32.dll", 13);
    memset(hinfo.imports[6].func, 0,
           sizeof(hinfo.imports[6].func));
    memcpy(hinfo.imports[6].func, "HeapAlloc", 10);
    pe_set_context(&hinfo, &pio, &img);
    r = frame_regs(frame, 0x1000 + 6);
    r->rcx = 0x10000;
    r->r8 = 100;
    int64_t p1 = pe_win32_dispatch(6, r);
    check(p1 == (int64_t)(uintptr_t)(arena + 16384),
          "HeapAlloc returns the brk start");
    r = frame_regs(frame, 0x1000 + 6);
    r->rcx = 0x10000;
    r->r8 = 100;
    int64_t p2 = pe_win32_dispatch(6, r);
    check(p2 > p1, "HeapAlloc advances");
    /* ExitProcess(7) */
    pe_set_context(&info, &pio, &img);
    compat_reset_state();
    r = frame_regs(frame, 0x1000 + 2);
    r->rcx = 7;
    check(pe_win32_dispatch(2, r) == 0, "ExitProcess returns 0");
    check(compat_exit_pending == 1 && compat_exit_code == 7,
          "ExitProcess sets the exit state");

    /* ---- 拡大した Win32 API ---- */
    pe_info xinfo = info;
    for (int i = 0; i < XN; i++) {
        int idx = 6 + i;
        memset(xinfo.imports[idx].dll, 0,
               sizeof(xinfo.imports[idx].dll));
        memcpy(xinfo.imports[idx].dll, "KERNEL32.dll", 13);
        memset(xinfo.imports[idx].func, 0,
               sizeof(xinfo.imports[idx].func));
        memcpy(xinfo.imports[idx].func, XNAMES[i],
               strlen(XNAMES[i]));
    }
    xinfo.import_count = 6 + XN;
    pe_io xpio = pio;
    xpio.image_name = "hello2-pe.exe";
    xpio.unix_time = fake_unix_time;
    pe_set_context(&xinfo, &xpio, &img);
    compat_reset_state();
    /* バッファ: 文字列 1024、結果 2048、構造体 3072、数値 1040。 */
    uint64_t *sargs2 = (uint64_t *)(uintptr_t)(arena + 32768);

    /* CreateFileA("pe2.txt") + WriteFile("0123456789")。
     * 書き込みは CloseHandle で VFS へ反映される。 */
    memcpy(arena + 1024, "pe2.txt", 8);
    sargs2[5] = 2; /* CREATE_ALWAYS */
    sargs2[6] = 0;
    sargs2[7] = 0;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = 0x40000000ULL;
    int64_t h2 = pe_win32_dispatch(3, r);
    check(h2 >= 0x100, "CreateFileA pe2.txt returns a handle");
    memcpy(arena + 1024, "0123456789", 10);
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = (uint64_t)h2;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    r->r8 = 10;
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(1, r) == 1, "WriteFile pe2.txt");
    /* GetFileSize -> 10、高位 0 */
    *(uint32_t *)(arena + 1040) = 0xDEAD;
    r = frame_regs(frame, xidx("GetFileSize"));
    r->rcx = (uint64_t)h2;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("GetFileSize"), r) == 10,
          "GetFileSize returns 10");
    check(*(uint32_t *)(arena + 1040) == 0,
          "GetFileSize high dword is 0");
    /* 書き込みハンドルでのシーク: BEGIN 5、END 0 -> 10 */
    r = frame_regs(frame, xidx("SetFilePointer"));
    r->rcx = (uint64_t)h2;
    r->rdx = 5;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(xidx("SetFilePointer"), r) == 5,
          "SetFilePointer BEGIN 5");
    r = frame_regs(frame, xidx("SetFilePointer"));
    r->rcx = (uint64_t)h2;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 2;
    check(pe_win32_dispatch(xidx("SetFilePointer"), r) == 10,
          "SetFilePointer END 0");
    r = frame_regs(frame, 0x1000 + 5);
    r->rcx = (uint64_t)h2;
    check(pe_win32_dispatch(5, r) == 1, "CloseHandle pe2.txt");
    /* 読み直し: GENERIC_READ で開く */
    memcpy(arena + 1024, "pe2.txt", 8);
    sargs2[5] = 3; /* OPEN_EXISTING */
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = 0x80000000ULL;
    int64_t h3 = pe_win32_dispatch(3, r);
    check(h3 >= 0x100, "reopen pe2.txt for reading");
    r = frame_regs(frame, xidx("GetFileSize"));
    r->rcx = (uint64_t)h3;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("GetFileSize"), r) == 10,
          "GetFileSize of reopened file is 10");
    r = frame_regs(frame, xidx("SetFilePointer"));
    r->rcx = (uint64_t)h3;
    r->rdx = 5;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(xidx("SetFilePointer"), r) == 5,
          "SetFilePointer BEGIN 5 on read handle");
    r = frame_regs(frame, 0x1000 + 4);
    r->rcx = (uint64_t)h3;
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = 5;
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(4, r) == 1, "ReadFile after seek");
    check(memcmp(arena + 2048, "56789", 5) == 0,
          "ReadFile got bytes 5..9");
    /* FILE_CURRENT -3 -> 7、FILE_END 0 -> 10 */
    r = frame_regs(frame, xidx("SetFilePointer"));
    r->rcx = (uint64_t)h3;
    r->rdx = (uint64_t)-3;
    r->r8 = 0;
    r->r9 = 1;
    check(pe_win32_dispatch(xidx("SetFilePointer"), r) == 7,
          "SetFilePointer CURRENT -3");
    r = frame_regs(frame, xidx("SetFilePointer"));
    r->rcx = (uint64_t)h3;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 2;
    check(pe_win32_dispatch(xidx("SetFilePointer"), r) == 10,
          "SetFilePointer END 0");
    r = frame_regs(frame, 0x1000 + 5);
    r->rcx = (uint64_t)h3;
    check(pe_win32_dispatch(5, r) == 1, "CloseHandle pe2.txt");
    /* GetFileAttributesA */
    memcpy(arena + 1024, "pe2.txt", 8);
    r = frame_regs(frame, xidx("GetFileAttributesA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("GetFileAttributesA"), r) == 0x80,
          "GetFileAttributesA pe2.txt is NORMAL");
    memcpy(arena + 1024, "nope.txt", 9);
    r = frame_regs(frame, xidx("GetFileAttributesA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("GetFileAttributesA"), r) ==
              (int64_t)0xFFFFFFFFu,
          "GetFileAttributesA missing returns -1");
    r = frame_regs(frame, xidx("GetLastError"));
    check(pe_win32_dispatch(xidx("GetLastError"), r) == 2,
          "GetLastError is 2 after missing file");
    /* CopyFileA / MoveFileA / DeleteFileA */
    memcpy(arena + 1024, "pe2.txt", 8);
    memcpy(arena + 2048, "pe2copy.txt", 12);
    r = frame_regs(frame, xidx("CopyFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = 0;
    check(pe_win32_dispatch(xidx("CopyFileA"), r) == 1,
          "CopyFileA succeeds");
    r = frame_regs(frame, xidx("CopyFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = 1;
    check(pe_win32_dispatch(xidx("CopyFileA"), r) == 0,
          "CopyFileA with fail-if-exists fails");
    r = frame_regs(frame, xidx("GetLastError"));
    check(pe_win32_dispatch(xidx("GetLastError"), r) == 80,
          "GetLastError is 80 after existing copy");
    memcpy(arena + 1024, "pe2copy.txt", 12);
    memcpy(arena + 2048, "pe2moved.txt", 13);
    r = frame_regs(frame, xidx("MoveFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = 0;
    check(pe_win32_dispatch(xidx("MoveFileA"), r) == 1,
          "MoveFileA succeeds");
    memcpy(arena + 1024, "pe2copy.txt", 12);
    r = frame_regs(frame, xidx("GetFileAttributesA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("GetFileAttributesA"), r) ==
              (int64_t)0xFFFFFFFFu,
          "moved-away file is gone");
    memcpy(arena + 1024, "pe2moved.txt", 13);
    r = frame_regs(frame, xidx("DeleteFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("DeleteFileA"), r) == 1,
          "DeleteFileA succeeds");
    r = frame_regs(frame, xidx("DeleteFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("DeleteFileA"), r) == 0,
          "DeleteFileA of missing file fails");
    /* カレントディレクトリ */
    r = frame_regs(frame, xidx("GetCurrentDirectoryA"));
    r->rcx = 64;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("GetCurrentDirectoryA"), r) == 2,
          "GetCurrentDirectoryA returns 2");
    check(strcmp((char *)(arena + 1024), ".\\") == 0,
          "default cwd is .\\");
    memcpy(arena + 1024, "nope", 5);
    r = frame_regs(frame, xidx("SetCurrentDirectoryA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("SetCurrentDirectoryA"), r) == 0,
          "SetCurrentDirectoryA to missing path fails");
    /* 環境変数 */
    memcpy(arena + 1024, "FOO", 4);
    memcpy(arena + 2048, "bar", 4);
    r = frame_regs(frame, xidx("SetEnvironmentVariableA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    check(pe_win32_dispatch(xidx("SetEnvironmentVariableA"), r) == 1,
          "SetEnvironmentVariableA succeeds");
    r = frame_regs(frame, xidx("GetEnvironmentVariableA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = 64;
    check(pe_win32_dispatch(xidx("GetEnvironmentVariableA"), r) == 3,
          "GetEnvironmentVariableA returns 3");
    check(strcmp((char *)(arena + 2048), "bar") == 0,
          "environment value is bar");
    memcpy(arena + 1024, "MISSING", 8);
    r = frame_regs(frame, xidx("GetEnvironmentVariableA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = 64;
    check(pe_win32_dispatch(xidx("GetEnvironmentVariableA"), r) == 0,
          "missing env var returns 0");
    r = frame_regs(frame, xidx("GetLastError"));
    check(pe_win32_dispatch(xidx("GetLastError"), r) == 203,
          "GetLastError is 203 after missing env var");
    memcpy(arena + 1024, "FOO", 4);
    r = frame_regs(frame, xidx("SetEnvironmentVariableA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = 0;
    check(pe_win32_dispatch(xidx("SetEnvironmentVariableA"), r) == 1,
          "SetEnvironmentVariableA NULL deletes");
    /* モジュール名 / バージョン / 時刻 */
    r = frame_regs(frame, xidx("GetModuleFileNameA"));
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    r->r8 = 64;
    check(pe_win32_dispatch(xidx("GetModuleFileNameA"), r) == 13,
          "GetModuleFileNameA returns 13");
    check(strcmp((char *)(arena + 1024), "hello2-pe.exe") == 0,
          "module file name is hello2-pe.exe");
    r = frame_regs(frame, xidx("GetModuleHandleA"));
    r->rcx = 0;
    check(pe_win32_dispatch(xidx("GetModuleHandleA"), r) ==
              (int64_t)0x140000000ULL,
          "GetModuleHandleA NULL is the image base");
    memcpy(arena + 1024, "other.dll", 10);
    r = frame_regs(frame, xidx("GetModuleHandleA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("GetModuleHandleA"), r) == 0,
          "GetModuleHandleA of other DLL is NULL");
    r = frame_regs(frame, xidx("GetVersion"));
    int64_t ver = pe_win32_dispatch(xidx("GetVersion"), r);
    check((ver & 0xFF) == 10 && (ver >> 16) == 19045,
          "GetVersion is 10.0 build 19045");
    r = frame_regs(frame, xidx("GetSystemTime"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 3072);
    check(pe_win32_dispatch(xidx("GetSystemTime"), r) == 0,
          "GetSystemTime returns 0");
    check(*(uint16_t *)(arena + 3072) == 2023 &&
              *(uint16_t *)(arena + 3074) == 11 &&
              *(uint16_t *)(arena + 3076) == 2 &&
              *(uint16_t *)(arena + 3078) == 14 &&
              *(uint16_t *)(arena + 3080) == 22 &&
              *(uint16_t *)(arena + 3082) == 13 &&
              *(uint16_t *)(arena + 3084) == 20,
          "GetSystemTime is 2023-11-14 Tue 22:13:20");
    /* コンソール情報 */
    *(uint32_t *)(arena + 1040) = 0;
    r = frame_regs(frame, xidx("GetConsoleMode"));
    r->rcx = 1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("GetConsoleMode"), r) == 1,
          "GetConsoleMode returns TRUE");
    check(*(uint32_t *)(arena + 1040) == 7,
          "console mode is 7");
    r = frame_regs(frame, xidx("SetConsoleMode"));
    r->rcx = 1;
    r->rdx = 7;
    check(pe_win32_dispatch(xidx("SetConsoleMode"), r) == 1,
          "SetConsoleMode returns TRUE");
    r = frame_regs(frame, xidx("GetConsoleScreenBufferInfo"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 3072);
    check(pe_win32_dispatch(xidx("GetConsoleScreenBufferInfo"), r) == 1,
          "GetConsoleScreenBufferInfo returns TRUE");
    check(*(uint16_t *)(arena + 3072) == 80 &&
              *(uint16_t *)(arena + 3074) == 25 &&
              *(uint16_t *)(arena + 3080) == 7 &&
              *(uint16_t *)(arena + 3086) == 79 &&
              *(uint16_t *)(arena + 3088) == 24,
          "screen buffer is 80x25, attrs 7, window 79x24");
    /* パス系 */
    r = frame_regs(frame, xidx("GetTempPathA"));
    r->rcx = 64;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("GetTempPathA"), r) == 2,
          "GetTempPathA returns 2");
    check(strcmp((char *)(arena + 1024), ".\\") == 0,
          "temp path is .\\");
    memcpy(arena + 1024, "a.txt", 6);
    r = frame_regs(frame, xidx("GetFullPathNameA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = 64;
    r->r8 = (uint64_t)(uintptr_t)(arena + 2048);
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("GetFullPathNameA"), r) == 5,
          "GetFullPathNameA returns 5");
    check(strcmp((char *)(arena + 2048), "a.txt") == 0,
          "full path is a.txt");
    check(*(uint64_t *)(arena + 1040) ==
              (uint64_t)(uintptr_t)(arena + 2048),
          "file part points at the file name");
    /* 検索 */
    memcpy(arena + 1024, "pe2.txt", 8);
    r = frame_regs(frame, xidx("FindFirstFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 3072);
    int64_t fh = pe_win32_dispatch(xidx("FindFirstFileA"), r);
    check(fh == 0x200, "FindFirstFileA returns 0x200");
    check(strcmp((char *)(arena + 3072 + 44), "pe2.txt") == 0,
          "find data name is pe2.txt");
    check(*(uint32_t *)(arena + 3072 + 32) == 10,
          "find data size is 10");
    r = frame_regs(frame, xidx("FindNextFileA"));
    r->rcx = (uint64_t)fh;
    r->rdx = (uint64_t)(uintptr_t)(arena + 3072);
    check(pe_win32_dispatch(xidx("FindNextFileA"), r) == 0,
          "FindNextFileA has no more pe2.txt");
    r = frame_regs(frame, xidx("GetLastError"));
    check(pe_win32_dispatch(xidx("GetLastError"), r) == 18,
          "GetLastError is 18 after no more files");
    r = frame_regs(frame, xidx("FindClose"));
    r->rcx = (uint64_t)fh;
    check(pe_win32_dispatch(xidx("FindClose"), r) == 1,
          "FindClose returns TRUE");
    memcpy(arena + 1024, "*.txt", 6);
    r = frame_regs(frame, xidx("FindFirstFileA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 3072);
    int64_t fh2 = pe_win32_dispatch(xidx("FindFirstFileA"), r);
    check(fh2 == 0x200, "FindFirstFileA *.txt returns 0x200");
    r = frame_regs(frame, xidx("FindNextFileA"));
    r->rcx = (uint64_t)fh2;
    r->rdx = (uint64_t)(uintptr_t)(arena + 3072);
    check(pe_win32_dispatch(xidx("FindNextFileA"), r) == 1,
          "FindNextFileA *.txt finds a second file");
    r = frame_regs(frame, xidx("FindClose"));
    r->rcx = (uint64_t)fh2;
    check(pe_win32_dispatch(xidx("FindClose"), r) == 1,
          "FindClose *.txt returns TRUE");
    /* SetLastError / GetLastError */
    r = frame_regs(frame, xidx("SetLastError"));
    r->rcx = 42;
    pe_win32_dispatch(xidx("SetLastError"), r);
    r = frame_regs(frame, xidx("GetLastError"));
    check(pe_win32_dispatch(xidx("GetLastError"), r) == 42,
          "SetLastError 42 then GetLastError is 42");
    /* 計算機名 / ユーザー名 */
    *(uint32_t *)(arena + 1040) = 64;
    r = frame_regs(frame, xidx("GetComputerNameA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("GetComputerNameA"), r) == 1,
          "GetComputerNameA returns TRUE");
    check(strcmp((char *)(arena + 1024), "PRISM") == 0,
          "computer name is PRISM");
    check(*(uint32_t *)(arena + 1040) == 5,
          "computer name length is 5");
    *(uint32_t *)(arena + 1040) = 64;
    r = frame_regs(frame, xidx("GetUserNameA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("GetUserNameA"), r) == 1,
          "GetUserNameA returns TRUE");
    check(strcmp((char *)(arena + 1024), "admin") == 0,
          "user name is admin");
    /* システム情報 / 起動情報 */
    r = frame_regs(frame, xidx("GetSystemInfo"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 3072);
    pe_win32_dispatch(xidx("GetSystemInfo"), r);
    check(*(uint16_t *)(arena + 3072) == 9 &&
              *(uint32_t *)(arena + 3076) == 4096 &&
              *(uint32_t *)(arena + 3104) == 1 &&
              *(uint32_t *)(arena + 3108) == 8664 &&
              *(uint32_t *)(arena + 3112) == 65536 &&
              *(uint16_t *)(arena + 3116) == 6,
          "GetSystemInfo fields are sane");
    r = frame_regs(frame, xidx("GetStartupInfoA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 3072);
    pe_win32_dispatch(xidx("GetStartupInfoA"), r);
    check(*(uint32_t *)(arena + 3072) == 96,
          "GetStartupInfoA cb is 96");
    r = frame_regs(frame, xidx("GetCurrentThreadId"));
    check(pe_win32_dispatch(xidx("GetCurrentThreadId"), r) == 1,
          "GetCurrentThreadId is 1");
    /* WriteConsoleW / ReadConsoleW */
    static const uint16_t w_hi[2] = {'H', 'i'};
    memcpy(arena + 1024, w_hi, 4);
    size_t out_before = g_out_len;
    r = frame_regs(frame, xidx("WriteConsoleW"));
    r->rcx = 1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    r->r8 = 2;
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("WriteConsoleW"), r) == 1,
          "WriteConsoleW returns TRUE");
    check(*(uint32_t *)(arena + 1040) == 2,
          "WriteConsoleW wrote 2 chars");
    check(g_out_len == out_before + 2 &&
              memcmp(g_out + out_before, "Hi", 2) == 0,
          "WriteConsoleW output is Hi");
    r = frame_regs(frame, xidx("ReadConsoleW"));
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 1024);
    r->r8 = 16;
    r->r9 = (uint64_t)(uintptr_t)(arena + 1040);
    check(pe_win32_dispatch(xidx("ReadConsoleW"), r) == 1,
          "ReadConsoleW returns TRUE");
    check(*(uint32_t *)(arena + 1040) == 0,
          "ReadConsoleW reads 0 from the fake input");
    /* GetDiskFreeSpaceA */
    sargs2[5] = (uint64_t)(uintptr_t)(arena + 2064);
    r = frame_regs(frame, xidx("GetDiskFreeSpaceA"));
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    r->r8 = (uint64_t)(uintptr_t)(arena + 2052);
    r->r9 = (uint64_t)(uintptr_t)(arena + 2056);
    check(pe_win32_dispatch(xidx("GetDiskFreeSpaceA"), r) == 1,
          "GetDiskFreeSpaceA returns TRUE");
    check(*(uint32_t *)(arena + 2048) == 8 &&
              *(uint32_t *)(arena + 2052) == 512 &&
              *(uint32_t *)(arena + 2056) == 100000 &&
              *(uint32_t *)(arena + 2064) == 200000,
          "disk free space values are sane");
    /* 文字列関数 */
    memcpy(arena + 1024, "hello", 6);
    r = frame_regs(frame, xidx("lstrlenA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    check(pe_win32_dispatch(xidx("lstrlenA"), r) == 5,
          "lstrlenA hello is 5");
    memcpy(arena + 2048, "abc", 4);
    r = frame_regs(frame, xidx("lstrcpyA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    check(pe_win32_dispatch(xidx("lstrcpyA"), r) ==
              (int64_t)(uintptr_t)(arena + 1024),
          "lstrcpyA returns the destination");
    check(strcmp((char *)(arena + 1024), "abc") == 0,
          "lstrcpyA copied abc");
    memcpy(arena + 2048, "de", 3);
    r = frame_regs(frame, xidx("lstrcatA"));
    r->rcx = (uint64_t)(uintptr_t)(arena + 1024);
    r->rdx = (uint64_t)(uintptr_t)(arena + 2048);
    check(pe_win32_dispatch(xidx("lstrcatA"), r) ==
              (int64_t)(uintptr_t)(arena + 1024),
          "lstrcatA returns the destination");
    check(strcmp((char *)(arena + 1024), "abcde") == 0,
          "lstrcatA made abcde");
    /* FormatMessageA */
    sargs2[5] = (uint64_t)(uintptr_t)(arena + 2048);
    sargs2[6] = 64;
    r = frame_regs(frame, xidx("FormatMessageA"));
    r->rcx = 0x1000;
    r->rdx = 0;
    r->r8 = 2;
    r->r9 = 0;
    check(pe_win32_dispatch(xidx("FormatMessageA"), r) == 15,
          "FormatMessageA returns 15");
    check(strcmp((char *)(arena + 2048), "Unknown error 2") == 0,
          "FormatMessageA text is Unknown error 2");

    /* ---- GUI 系 (USER32/GDI32、27H2 段階 3) ---- */
    {
        /* サブシステム 2 (GUI) の PE も解析できる。 */
        static uint8_t gpe[2048];
        size_t glen = build_pe(gpe, 0);
        put16(gpe, 0x80 + 24 + 68, 2);
        pe_info ginfo0;
        check(pe_parse(gpe, glen, &ginfo0) == 0,
              "GUI subsystem PE parses");
        check(ginfo0.subsystem == 2, "subsystem 2 read");
    }
    static const char *const UNAMES[] = {
        "RegisterClassExA", "CreateWindowExA", "ShowWindow",
        "GetMessageA",      "PeekMessageA",    "TranslateMessage",
        "DispatchMessageA", "PostQuitMessage", "InvalidateRect",
        "BeginPaint",       "EndPaint",        "DefWindowProcA",
        "DestroyWindow",    "IsWindow",        "GetClientRect",
        "SetWindowTextA",   "GetWindowTextA",  "FillRect",
        "SendMessageA",     "MessageBoxA",
        "LoadCursorA",      "SetCursor",
        "SetTimer",         "KillTimer",       "MoveWindow",
        "SetWindowPos",     "OpenClipboard",   "CloseClipboard",
        "EmptyClipboard",   "SetClipboardData", "GetClipboardData",
        "IsClipboardFormatAvailable", "GetWindowRect",
        "SetScrollRange",   "GetScrollRange",
        "SetScrollPos",     "GetScrollPos",
        "SetScrollInfo",    "GetScrollInfo",
        "GetDlgItem",       "SetDlgItemTextA",
        "GetDlgItemTextA",  "SetDlgItemInt",
        "GetDlgItemInt",    "EnableWindow",
        "IsWindowEnabled",  "GetWindowTextLengthA",
        "IsWindowVisible",  "GetParent",
        "GetWindow",        "DialogBoxParamA",
        "DialogBoxIndirectParamA", "CreateDialogParamA",
        "CreateDialogIndirectParamA", "EndDialog",
        "SetFocus",         "GetFocus",        "DefDlgProcA",
    };
    static const char *const GNAMES[] = {
        "CreateSolidBrush", "SelectObject", "TextOutA",
        "Rectangle",        "Ellipse",      "SetPixel",
        "GetPixel",         "DeleteObject", "GetStockObject",
        "SetTextColor",     "CreateFontA",  "CreateFontIndirectA",
    };
#define UNALL ((int)(sizeof(UNAMES) / sizeof(UNAMES[0])))
/* ginfo (段階 3〜8 の文脈) に載せる USER32 は先頭
 * 50 件まで (pe_info の imports は 64 件までしか
 * 入らない)。段階 9 の 5 件と段階 10 の 3 件は
 * 段階 9 の文脈 ginfo9 に載せる。 */
#define UN 50
#define GN ((int)(sizeof(GNAMES) / sizeof(GNAMES[0])))
    pe_info ginfo;
    memset(&ginfo, 0, sizeof(ginfo));
    ginfo.image_base = 0x140000000ULL;
    for (int i = 0; i < UN; i++) {
        memcpy(ginfo.imports[i].dll, "USER32.dll", 11);
        memcpy(ginfo.imports[i].func, UNAMES[i],
               strlen(UNAMES[i]) + 1);
    }
    for (int i = 0; i < GN; i++) {
        memcpy(ginfo.imports[UN + i].dll, "GDI32.dll", 10);
        memcpy(ginfo.imports[UN + i].func, GNAMES[i],
               strlen(GNAMES[i]) + 1);
    }
    ginfo.import_count = UN + GN;
    for (int i = 0; i < UN + GN; i++) {
        check(pe_import_supported(&ginfo.imports[i]),
              "GUI import recognised");
    }
    {
        pe_import bad;
        memset(&bad, 0, sizeof(bad));
        memcpy(bad.dll, "USER32.dll", 11);
        memcpy(bad.func, "MessageBoxA", 12);
        check(pe_import_supported(&bad),
              "MessageBoxA is supported (stage 4)");
        memcpy(bad.func, "LoadCursorA", 12);
        check(pe_import_supported(&bad),
              "LoadCursorA is supported (stage 6)");
        memcpy(bad.func, "LoadIconA", 10);
        check(!pe_import_supported(&bad),
              "LoadIconA still not supported");
        memcpy(bad.func, "DialogBoxParamA", 16);
        check(pe_import_supported(&bad),
              "DialogBoxParamA is supported (stage 9)");
        memcpy(bad.func, "CreateDialogParamA", 19);
        check(pe_import_supported(&bad),
              "CreateDialogParamA is supported (stage 9)");
        memcpy(bad.func, "EndDialog", 10);
        check(pe_import_supported(&bad),
              "EndDialog is supported (stage 9)");
        memcpy(bad.func, "DefDlgProcA", 12);
        check(pe_import_supported(&bad),
              "DefDlgProcA is supported (stage 10)");
        memcpy(bad.dll, "KERNEL32.dll", 13);
        memcpy(bad.func, "TextOutA", 9);
        check(!pe_import_supported(&bad),
              "TextOutA under KERNEL32 is not supported");
    }
    pe_io gpio;
    memset(&gpio, 0, sizeof(gpio));
    gpio.io = &g_gui_io;
    gpio.cmdline_va = (uint64_t)(uintptr_t)(arena + 40960);
    pe_set_context(&ginfo, &gpio, &img);
    compat_reset_state();
    gui_yield_pending = 0;

    uint64_t *gsargs = (uint64_t *)(uintptr_t)(arena + 32768);
    /* WNDCLASSEX を組む (arena+8192)。 */
    uint8_t *wc = arena + 8192;
    memset(wc, 0, 80);
    *(uint32_t *)(wc + 0) = 80;
    *(uint64_t *)(wc + 8) =
        (uint64_t)(uintptr_t)(arena + 60000); /* WndProc */
    *(uint64_t *)(wc + 48) = 0x8000;          /* WHITE_BRUSH */
    memcpy(arena + 8300, "TestWin", 8);
    *(uint64_t *)(wc + 64) = (uint64_t)(uintptr_t)(arena + 8300);
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    int64_t atom = pe_win32_dispatch(0, r);
    check(atom >= 0xC000, "RegisterClassExA returns an atom");
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) == 0,
          "duplicate class registration fails");

    /* CreateWindowExA: WM_NCCREATE → WM_CREATE の順に
     * WndProc 呼び出しが来て、最後に hwnd が返る。 */
    memcpy(arena + 8400, "TestWin", 8);
    memcpy(arena + 8450, "Title", 6);
    gsargs[5] = 40;   /* x */
    gsargs[6] = 30;   /* y */
    gsargs[7] = 400;  /* w */
    gsargs[8] = 300;  /* h */
    gsargs[9] = 0;
    gsargs[10] = 0;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8400);
    r->r8 = (uint64_t)(uintptr_t)(arena + 8450);
    r->r9 = 0x10000000ULL; /* WS_VISIBLE */
    pe_win32_dispatch(1, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "CreateWindow yields for WM_NCCREATE");
    uint64_t wp_addr;
    uint64_t cargs[4];
    pe_gui_call(&wp_addr, cargs);
    check(wp_addr == (uint64_t)(uintptr_t)(arena + 60000),
          "call target is the class WndProc");
    check(cargs[1] == 0x81, "first call is WM_NCCREATE");
    uint64_t hwnd = cargs[0];
    check(hwnd != 0, "hwnd assigned before WM_NCCREATE");
    compat_regs *cr = frame_regs(frame, 30);
    cr->r10 = 1;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "WM_CREATE follows as a continuation");
    pe_gui_call(&wp_addr, cargs);
    check(cargs[1] == 0x01, "second call is WM_CREATE");
    check(cargs[3] != 0, "WM_CREATE lParam is CREATESTRUCT");
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_RET,
          "CreateWindow completes after WM_CREATE");
    check(pe_gui_final_result() == hwnd,
          "CreateWindow result is the hwnd");
    pe_gui_clear_pending();

    /* IsWindow / GetClientRect */
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = hwnd;
    check(pe_win32_dispatch(13, r) == 1, "IsWindow true");
    r = frame_regs(frame, 0x1000 + 14);
    r->rcx = hwnd;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    check(pe_win32_dispatch(14, r) == 1, "GetClientRect ok");
    check(*(int32_t *)(arena + 8900 + 8) == 400 &&
              *(int32_t *)(arena + 8900 + 12) == 300,
          "client rect is 400x300");

    /* dirty なので GetMessage は WM_PAINT を即座に返す。 */
    uint64_t msgp = (uint64_t)(uintptr_t)(arena + 8500);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1,
          "GetMessage returns a message");
    check(*(uint64_t *)(arena + 8500) == hwnd &&
              *(uint32_t *)(arena + 8508) == 0x0F,
          "message is WM_PAINT for the window");
    /* DispatchMessage → WndProc 呼び出し。その中で描く。 */
    r = frame_regs(frame, 0x1000 + 6);
    r->rcx = msgp;
    pe_win32_dispatch(6, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "DispatchMessage yields to the WndProc");
    pe_gui_call(&wp_addr, cargs);
    check(cargs[1] == 0x0F, "dispatched message is WM_PAINT");
    /* BeginPaint */
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = hwnd;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    int64_t hdc = pe_win32_dispatch(9, r);
    check(hdc != 0, "BeginPaint returns an HDC");
    check(*(uint32_t *)(arena + 8700 + 8) == 1,
          "PAINTSTRUCT fErase is 1");
    check(*(int32_t *)(arena + 8700 + 20) == 400 &&
              *(int32_t *)(arena + 8700 + 24) == 300,
          "PAINTSTRUCT rcPaint is the client rect");
    /* CreateSolidBrush + FillRect */
    r = frame_regs(frame, 0x1000 + UN + 0);
    r->rcx = 0x112233;
    int64_t brush = pe_win32_dispatch(UN + 0, r);
    check(brush != 0, "CreateSolidBrush returns a handle");
    *(int32_t *)(arena + 8900 + 0) = 0;
    *(int32_t *)(arena + 8900 + 4) = 0;
    *(int32_t *)(arena + 8900 + 8) = 400;
    *(int32_t *)(arena + 8900 + 12) = 300;
    fake_fills = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdc;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush;
    check(pe_win32_dispatch(17, r) == 1, "FillRect ok");
    check(fake_fills >= 1 && last_fill[0] == 40 &&
              last_fill[1] == 30 && last_fill[2] == 400 &&
              last_fill[3] == 300 && last_fill[4] == 0x112233,
          "FillRect painted the client at the window origin");
    /* TextOutA (段階 6 からは遮蔽判定のため 1 文字ずつ
     * 描く: 先頭文字の位置と呼び出し回数で確かめる) */
    memcpy(arena + 9000, "HI", 2);
    gsargs[5] = 2;
    fake_texts = 0;
    r = frame_regs(frame, 0x1000 + UN + 2);
    r->rcx = (uint64_t)hdc;
    r->rdx = 20;
    r->r8 = 20;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    check(pe_win32_dispatch(UN + 2, r) == 1, "TextOutA ok");
    check(strcmp(first_text, "H") == 0 &&
              first_text_xy[0] == 60 && first_text_xy[1] == 50,
          "TextOutA drew at client offset (60,50)");
    check(fake_texts == 2, "TextOutA drew both characters");
    /* Rectangle / Ellipse / SetPixel / GetPixel */
    r = frame_regs(frame, 0x1000 + UN + 3);
    r->rcx = (uint64_t)hdc;
    r->rdx = 10;
    r->r8 = 10;
    r->r9 = 60;
    gsargs[5] = 40;
    check(pe_win32_dispatch(UN + 3, r) == 1, "Rectangle ok");
    /* 選択したブラシで Rectangle の内側が塗られる */
    r = frame_regs(frame, 0x1000 + UN + 0);
    r->rcx = 0x27AE60;
    int64_t gbrush = pe_win32_dispatch(UN + 0, r);
    check(gbrush != 0, "CreateSolidBrush green");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdc;
    r->rdx = (uint64_t)gbrush;
    check(pe_win32_dispatch(UN + 1, r) != 0, "SelectObject brush");
    fake_fills = 0;
    r = frame_regs(frame, 0x1000 + UN + 3);
    r->rcx = (uint64_t)hdc;
    r->rdx = 200;
    r->r8 = 40;
    r->r9 = 320;
    gsargs[5] = 120;
    check(pe_win32_dispatch(UN + 3, r) == 1, "Rectangle green ok");
    check(fill_seen(240, 70, 120, 80, 0x27AE60),
          "Rectangle filled with the selected brush");
    r = frame_regs(frame, 0x1000 + UN + 4);
    r->rcx = (uint64_t)hdc;
    r->rdx = 10;
    r->r8 = 60;
    r->r9 = 110;
    gsargs[5] = 100;
    check(pe_win32_dispatch(UN + 4, r) == 1, "Ellipse ok");
    r = frame_regs(frame, 0x1000 + UN + 5);
    r->rcx = (uint64_t)hdc;
    r->rdx = 5;
    r->r8 = 5;
    r->r9 = 0xFF0000;
    check(pe_win32_dispatch(UN + 5, r) == 0xFF0000,
          "SetPixel returns the color");
    r = frame_regs(frame, 0x1000 + UN + 6);
    r->rcx = (uint64_t)hdc;
    r->rdx = 5;
    r->r8 = 5;
    check(pe_win32_dispatch(UN + 6, r) == 0xAABBCC,
          "GetPixel reads through the ext hook");
    /* EndPaint で flush される */
    int flushes_before = fake_flushes;
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = hwnd;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    check(pe_win32_dispatch(10, r) == 1, "EndPaint ok");
    check(fake_flushes > flushes_before, "EndPaint flushed");
    /* WndProc が 0 で戻ったことにする */
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 0,
          "DispatchMessage result is the WndProc result");
    pe_gui_clear_pending();

    /* キー入力: KEYDOWN → TranslateMessage → WM_CHAR */
    pe_input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x41;
    ev.ch = 'a';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage key");
    check(*(uint32_t *)(arena + 8508) == 0x100 &&
              *(uint64_t *)(arena + 8516) == 0x41,
          "message is WM_KEYDOWN vk=A");
    r = frame_regs(frame, 0x1000 + 5);
    r->rcx = msgp;
    check(pe_win32_dispatch(5, r) == 1,
          "TranslateMessage made a WM_CHAR");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage char");
    check(*(uint32_t *)(arena + 8508) == 0x102 &&
              *(uint64_t *)(arena + 8516) == 'a',
          "message is WM_CHAR 'a'");

    /* 空なら GetMessage は待ちに入る。マウス入力で起きる。 */
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    pe_win32_dispatch(3, r);
    check(pe_gui_pending() == PE_GUI_Y_WAIT,
          "GetMessage waits when the queue is empty");
    {
        uint64_t wp = 0, wr = 0;
        uint8_t wbuf[48];
        check(pe_gui_wait_take(&wp, wbuf, &wr) == 0,
              "wait not satisfied yet");
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_MOUSE;
        ev.x = 100;
        ev.y = 80;
        ev.buttons = 1;
        pe_gui_push_input(&ev);
        check(pe_gui_wait_take(&wp, wbuf, &wr) == 1,
              "mouse input satisfies the wait");
        check(wp == msgp, "wait writes to the guest MSG");
        memcpy((uint8_t *)(uintptr_t)msgp, wbuf, 48);
    }
    check(pe_gui_final_result() == 1, "wait result is TRUE");
    check(*(uint32_t *)(arena + 8508) == 0x200,
          "first mouse message is WM_MOUSEMOVE");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage click");
    check(*(uint32_t *)(arena + 8508) == 0x201,
          "message is WM_LBUTTONDOWN");
    check((*(uint64_t *)(arena + 8524) & 0xFFFF) == 60 &&
              ((*(uint64_t *)(arena + 8524) >> 16) & 0xFFFF) ==
                  50,
          "click coords are client-relative (60,50)");

    /* SendMessage は同期呼び出しで戻り値が返る */
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = hwnd;
    r->rdx = 0x400;
    r->r8 = 7;
    r->r9 = 8;
    pe_win32_dispatch(18, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "SendMessage yields to the WndProc");
    pe_gui_call(&wp_addr, cargs);
    check(cargs[1] == 0x400 && cargs[2] == 7 && cargs[3] == 8,
          "SendMessage args reach the call");
    cr = frame_regs(frame, 30);
    cr->r10 = 42;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 42,
          "SendMessage result is 42");
    pe_gui_clear_pending();

    /* PostQuitMessage → GetMessage は 0 を返す */
    r = frame_regs(frame, 0x1000 + 7);
    r->rcx = 5;
    pe_win32_dispatch(7, r);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 0,
          "GetMessage returns 0 on WM_QUIT");
    check(*(uint32_t *)(arena + 8508) == 0x12 &&
              *(uint64_t *)(arena + 8516) == 5,
          "WM_QUIT carries the exit code");

    /* DestroyWindow → WM_DESTROY の呼び出し後に窓が消える */
    r = frame_regs(frame, 0x1000 + 12);
    r->rcx = hwnd;
    pe_win32_dispatch(12, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "DestroyWindow yields for WM_DESTROY");
    pe_gui_call(&wp_addr, cargs);
    check(cargs[1] == 0x02, "destroy call is WM_DESTROY");
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 1,
          "DestroyWindow result is TRUE");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = hwnd;
    check(pe_win32_dispatch(13, r) == 0,
          "IsWindow false after destroy");

    /* 未登録クラスでの作成は失敗し、yield しない */
    memcpy(arena + 8400, "NoSuchClass", 12);
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8400);
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(1, r) == 0,
          "CreateWindow with unknown class fails");
    check(pe_gui_pending() == PE_GUI_Y_NONE,
          "failed create does not yield");

    /* ---- 段階 4: 子窓・コントロール・MessageBox ---- */
    pe_set_context(&ginfo, &gpio, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage4 class registered");
    /* 親の無いコントロールは失敗する。 */
    memcpy(arena + 9100, "BUTTON", 7);
    gsargs[5] = 0;
    gsargs[6] = 0;
    gsargs[7] = 50;
    gsargs[8] = 20;
    gsargs[9] = 0;
    gsargs[10] = 0;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9100);
    r->r8 = 0;
    r->r9 = 0x50000000ULL; /* WS_CHILD | WS_VISIBLE */
    check(pe_win32_dispatch(1, r) == 0,
          "control without a parent fails");
    check(pe_gui_pending() == PE_GUI_Y_NONE,
          "failed control create does not yield");
    /* 親窓 (40,30) 480x340 を作る。クラス名の置き場は
     * 前の失敗テストで上書きされているので書き直す。 */
    memcpy(arena + 8400, "TestWin", 8);
    gsargs[5] = 40;
    gsargs[6] = 30;
    gsargs[7] = 480;
    gsargs[8] = 340;
    gsargs[9] = 0;
    gsargs[10] = 0;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8400);
    r->r8 = (uint64_t)(uintptr_t)(arena + 8450);
    r->r9 = 0x10000000ULL;
    pe_win32_dispatch(1, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "stage4 parent yields for WM_NCCREATE");
    pe_gui_call(&wp_addr, cargs);
    uint64_t parent = cargs[0];
    cr = frame_regs(frame, 30);
    cr->r10 = 1;
    pe_wndproc_returned(cr);
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == parent,
          "stage4 parent created");
    pe_gui_clear_pending();
    /* BUTTON 子 (10,10) 80x28、ID 102: yield せず即返る。 */
    memcpy(arena + 9150, "SET", 4);
    gsargs[5] = 10;
    gsargs[6] = 10;
    gsargs[7] = 80;
    gsargs[8] = 28;
    gsargs[9] = parent;
    gsargs[10] = 102;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9100);
    r->r8 = (uint64_t)(uintptr_t)(arena + 9150);
    r->r9 = 0x50000000ULL;
    int64_t btn = pe_win32_dispatch(1, r);
    check(btn != 0, "BUTTON child created");
    check(pe_gui_pending() == PE_GUI_Y_NONE,
          "control creation does not yield");
    check(fill_seen(50, 40, 80, 28, 0xF0F0F0),
          "BUTTON painted at the parent-relative position");
    /* EDIT 子 (10,50) 120x28、ID 101。 */
    memcpy(arena + 9200, "EDIT", 5);
    gsargs[5] = 10;
    gsargs[6] = 50;
    gsargs[7] = 120;
    gsargs[8] = 28;
    gsargs[9] = parent;
    gsargs[10] = 101;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9200);
    r->r8 = 0;
    r->r9 = 0x50000000ULL;
    int64_t edit = pe_win32_dispatch(1, r);
    check(edit != 0, "EDIT child created");
    check(fill_seen(50, 80, 120, 28, 0xFFFFFF),
          "EDIT painted white at the parent-relative position");
    /* STATIC 子 (10,90) 160x28、ID 103、初期文字 "EMPTY"。 */
    memcpy(arena + 9300, "STATIC", 7);
    memcpy(arena + 9350, "EMPTY", 6);
    gsargs[5] = 10;
    gsargs[6] = 90;
    gsargs[7] = 160;
    gsargs[8] = 28;
    gsargs[9] = parent;
    gsargs[10] = 103;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9300);
    r->r8 = (uint64_t)(uintptr_t)(arena + 9350);
    r->r9 = 0x50000000ULL;
    int64_t stat = pe_win32_dispatch(1, r);
    check(stat != 0, "STATIC child created");
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)stat;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 5 &&
              strcmp((char *)(arena + 9400), "EMPTY") == 0,
          "STATIC text read back");
    /* チェックボックス (200,10) 90x28、ID 104。 */
    memcpy(arena + 9450, "CHK", 4);
    gsargs[5] = 200;
    gsargs[6] = 10;
    gsargs[7] = 90;
    gsargs[8] = 28;
    gsargs[9] = parent;
    gsargs[10] = 104;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9100);
    r->r8 = (uint64_t)(uintptr_t)(arena + 9450);
    r->r9 = 0x50000003ULL; /* CHILD | VISIBLE | AUTOCHECKBOX */
    int64_t chk = pe_win32_dispatch(1, r);
    check(chk != 0, "checkbox created");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)chk;
    r->rdx = 0xF0; /* BM_GETCHECK */
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(18, r) == 0,
          "BM_GETCHECK starts unchecked");
    check(pe_gui_pending() == PE_GUI_Y_NONE,
          "control SendMessage does not yield");
    /* EDIT をクリックして "hi" と打つ。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 60;
    ev.y = 90;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x48;
    ev.ch = 'h';
    pe_gui_push_input(&ev);
    ev.vk = 0x49;
    ev.ch = 'i';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edit;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 2 &&
              strcmp((char *)(arena + 9400), "hi") == 0,
          "EDIT accepted the typed text");
    /* EN_CHANGE が親へ 2 回届く。 */
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage EN_CHANGE");
    check(*(uint64_t *)(arena + 8500) == parent &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              (*(uint64_t *)(arena + 8516) >> 16) == 0x300 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 101 &&
              *(uint64_t *)(arena + 8524) == (uint64_t)edit,
          "EN_CHANGE notified to the parent");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1,
          "second EN_CHANGE delivered");
    /* BUTTON をクリックすると BN_CLICKED が親へ届く。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 90;
    ev.y = 54;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage BN_CLICKED");
    check(*(uint64_t *)(arena + 8500) == parent &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 102 &&
              (*(uint64_t *)(arena + 8516) >> 16) == 0 &&
              *(uint64_t *)(arena + 8524) == (uint64_t)btn,
          "BN_CLICKED notified to the parent");
    /* チェックボックスをクリックすると反転して通知される。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 285;
    ev.y = 54;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1,
          "GetMessage checkbox BN_CLICKED");
    check((*(uint64_t *)(arena + 8516) & 0xFFFF) == 104,
          "checkbox command id is 104");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)chk;
    r->rdx = 0xF0;
    check(pe_win32_dispatch(18, r) == 1,
          "checkbox toggled on click");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)chk;
    r->rdx = 0xF1; /* BM_SETCHECK */
    r->r8 = 0;
    check(pe_win32_dispatch(18, r) == 0, "BM_SETCHECK returns 0");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)chk;
    r->rdx = 0xF0;
    check(pe_win32_dispatch(18, r) == 0,
          "BM_SETCHECK cleared the check");
    /* MessageBoxA: モーダル待ちに入り、OK で IDOK が返る。
     * 箱はサーフェス中央 (150,165) 340x150、OK ボタンは
     * (276,277) 88x26 で中心は (320,290)。 */
    memcpy(arena + 9500, "Applied", 8);
    memcpy(arena + 9550, "GUI2", 5);
    r = frame_regs(frame, 0x1000 + 19);
    r->rcx = parent;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9500);
    r->r8 = (uint64_t)(uintptr_t)(arena + 9550);
    r->r9 = 0; /* MB_OK */
    pe_win32_dispatch(19, r);
    check(pe_gui_pending() == PE_GUI_Y_MSGBOX,
          "MessageBox yields as modal");
    {
        uint64_t mres = 0;
        check(pe_gui_msgbox_take(&mres) == 0,
              "MessageBox not dismissed yet");
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_MOUSE;
        ev.x = 320;
        ev.y = 290;
        ev.buttons = 1;
        pe_gui_push_input(&ev);
        ev.buttons = 0;
        pe_gui_push_input(&ev);
        check(pe_gui_msgbox_take(&mres) == 1 && mres == 1,
              "MessageBox OK returns IDOK");
        check(pe_gui_final_result() == 1,
              "MessageBox final result is IDOK");
    }
    pe_gui_clear_pending();
    /* 登録クラスの子窓: CREATESTRUCT の hwndParent。 */
    gsargs[5] = 20;
    gsargs[6] = 130;
    gsargs[7] = 100;
    gsargs[8] = 60;
    gsargs[9] = parent;
    gsargs[10] = 0;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8400);
    r->r8 = 0;
    r->r9 = 0x50000000ULL;
    pe_win32_dispatch(1, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "child window yields for WM_NCCREATE");
    pe_gui_call(&wp_addr, cargs);
    uint64_t child = cargs[0];
    check(child != 0 && child != parent, "child hwnd assigned");
    check(*(uint64_t *)(cargs[3] + 24) == parent,
          "CREATESTRUCT hwndParent is the parent");
    cr = frame_regs(frame, 30);
    cr->r10 = 1;
    pe_wndproc_returned(cr);
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == child,
          "child window created");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 14);
    r->rcx = child;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    check(pe_win32_dispatch(14, r) == 1 &&
              *(int32_t *)(arena + 8900 + 8) == 100 &&
              *(int32_t *)(arena + 8900 + 12) == 60,
          "child client rect is 100x60");
    /* 親を壊すと子窓もコントロールも一緒に消える。 */
    r = frame_regs(frame, 0x1000 + 12);
    r->rcx = parent;
    pe_win32_dispatch(12, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "DestroyWindow yields for WM_DESTROY");
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = parent;
    check(pe_win32_dispatch(13, r) == 0,
          "parent gone after destroy");
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = (uint64_t)btn;
    check(pe_win32_dispatch(13, r) == 0,
          "controls die with the parent");
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = child;
    check(pe_win32_dispatch(13, r) == 0,
          "child window dies with the parent");

    /* ---- 段階 6: WM_KEYUP・カーソル・フォント・重なり ---- */
    pe_set_context(&ginfo, &gpio, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage6 class registered");
    uint64_t winA = create_app_window(frame, gsargs, 40, 30,
                                      400, 300);
    check(winA != 0, "stage6 window A created");
    /* BeginPaint で A の dirty を落として HDC を得る。 */
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    int64_t hdcA = pe_win32_dispatch(9, r);
    check(hdcA != 0, "stage6 BeginPaint A");
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = winA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);

    /* WM_KEYUP: 押下 → 解放の順に届き、解放では
     * WM_CHAR が作られない。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x41;
    ev.ch = 'a';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage keydown A");
    check(*(uint32_t *)(arena + 8508) == 0x100,
          "stage6 first message is WM_KEYDOWN");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x41;
    ev.up = 1;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage keyup A");
    check(*(uint32_t *)(arena + 8508) == 0x101 &&
              *(uint64_t *)(arena + 8516) == 0x41 &&
              (*(uint64_t *)(arena + 8524) & 0x80000000ULL) != 0,
          "WM_KEYUP delivered with transition bit set");
    r = frame_regs(frame, 0x1000 + 5);
    r->rcx = msgp;
    check(pe_win32_dispatch(5, r) == 0,
          "TranslateMessage makes no WM_CHAR from WM_KEYUP");
    /* キューが空なので GetMessage は待ちに入る。 */
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    pe_win32_dispatch(3, r);
    check(pe_gui_pending() == PE_GUI_Y_WAIT,
          "no WM_CHAR queued after WM_KEYUP");
    {
        uint64_t wp = 0, wr = 0;
        uint8_t wbuf[48];
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_MOUSE;
        ev.x = 100;
        ev.y = 80;
        ev.buttons = 0;
        pe_gui_push_input(&ev);
        check(pe_gui_wait_take(&wp, wbuf, &wr) == 1,
              "stage6 wait satisfied by mouse move");
    }
    pe_gui_clear_pending();

    /* カーソル: LoadCursorA の成否と SetCursor の形状。 */
    r = frame_regs(frame, 0x1000 + 20);
    r->rcx = 0;
    r->rdx = 32513; /* IDC_IBEAM */
    check(pe_win32_dispatch(20, r) == 0xA001,
          "LoadCursorA IDC_IBEAM returns a handle");
    r = frame_regs(frame, 0x1000 + 20);
    r->rcx = 0;
    r->rdx = 32512; /* IDC_ARROW */
    check(pe_win32_dispatch(20, r) == 0xA000,
          "LoadCursorA IDC_ARROW returns a handle");
    r = frame_regs(frame, 0x1000 + 20);
    r->rcx = 0;
    r->rdx = 9999;
    check(pe_win32_dispatch(20, r) == 0,
          "LoadCursorA with an unknown id fails");
    r = frame_regs(frame, 0x1000 + 20);
    r->rcx = 0;
    r->rdx = 0x20000; /* 文字列の名前は未対応 */
    check(pe_win32_dispatch(20, r) == 0,
          "LoadCursorA with a string name fails");
    r = frame_regs(frame, 0x1000 + 21);
    r->rcx = 0xA001;
    check(pe_win32_dispatch(21, r) == 0xA000,
          "SetCursor returns the previous (arrow) handle");
    check(pe_gui_cursor_shape() == 1,
          "cursor shape is now I-beam");
    r = frame_regs(frame, 0x1000 + 21);
    r->rcx = 0;
    check(pe_win32_dispatch(21, r) == 0xA001,
          "SetCursor(NULL) returns the I-beam handle");
    check(pe_gui_cursor_shape() == -1,
          "cursor hidden after SetCursor(NULL)");
    r = frame_regs(frame, 0x1000 + 21);
    r->rcx = 0xA002; /* IDC_WAIT */
    pe_win32_dispatch(21, r);
    check(pe_gui_cursor_shape() == 2,
          "cursor shape is now the wait cursor");
    r = frame_regs(frame, 0x1000 + 21);
    r->rcx = 0x777;
    check(pe_win32_dispatch(21, r) == 0,
          "SetCursor with a bogus handle fails");
    check(pe_gui_cursor_shape() == 2,
          "cursor unchanged after failed SetCursor");

    /* フォント: CreateFontA → SelectObject → TextOutA が
     * AA フックへ px と太さを渡す。 */
    gsargs[5] = 700; /* weight */
    r = frame_regs(frame, 0x1000 + UN + 10);
    r->rcx = 0xFFFFFFE0ULL; /* height = -32 */
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 0;
    int64_t font1 = pe_win32_dispatch(UN + 10, r);
    check(font1 != 0, "CreateFontA returns a handle");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)font1;
    check(pe_win32_dispatch(UN + 1, r) == 0x8000 + 17,
          "SelectObject font returns the stock font");
    memcpy(arena + 9000, "AB", 2);
    gsargs[5] = 2;
    fake_aa_calls = 0;
    r = frame_regs(frame, 0x1000 + UN + 2);
    r->rcx = (uint64_t)hdcA;
    r->rdx = 10;
    r->r8 = 10;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    check(pe_win32_dispatch(UN + 2, r) == 1,
          "TextOutA with a font ok");
    check(fake_aa_calls == 1 && fake_aa_px == 32 &&
              fake_aa_bold == 1 &&
              strcmp(fake_aa_text, "AB") == 0 &&
              fake_aa_xy[0] == 50 && fake_aa_xy[1] == 40,
          "TextOutA used the selected 32px bold font");
    /* CreateFontIndirectA: LOGFONTA から作る。 */
    memset(arena + 9600, 0, 64);
    *(int32_t *)(arena + 9600 + 0) = -12;
    *(int32_t *)(arena + 9600 + 16) = 400;
    r = frame_regs(frame, 0x1000 + UN + 11);
    r->rcx = (uint64_t)(uintptr_t)(arena + 9600);
    int64_t font2 = pe_win32_dispatch(UN + 11, r);
    check(font2 != 0 && font2 != font1,
          "CreateFontIndirectA returns a handle");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)font2;
    check(pe_win32_dispatch(UN + 1, r) == font1,
          "SelectObject returns the previous font");
    fake_aa_calls = 0;
    r = frame_regs(frame, 0x1000 + UN + 2);
    r->rcx = (uint64_t)hdcA;
    r->rdx = 10;
    r->r8 = 10;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    pe_win32_dispatch(UN + 2, r);
    check(fake_aa_calls == 1 && fake_aa_px == 12 &&
              fake_aa_bold == 0,
          "TextOutA used the 12px regular font");
    /* ストックフォント (DEFAULT_GUI_FONT = 17)。 */
    r = frame_regs(frame, 0x1000 + UN + 8);
    r->rcx = 17;
    int64_t stockfont = pe_win32_dispatch(UN + 8, r);
    check(stockfont == 0x8000 + 17,
          "GetStockObject DEFAULT_GUI_FONT");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)stockfont;
    pe_win32_dispatch(UN + 1, r);
    fake_aa_calls = 0;
    r = frame_regs(frame, 0x1000 + UN + 2);
    r->rcx = (uint64_t)hdcA;
    r->rdx = 10;
    r->r8 = 10;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    pe_win32_dispatch(UN + 2, r);
    check(fake_aa_calls == 1 && fake_aa_px == 16 &&
              fake_aa_bold == 0,
          "TextOutA used the stock 16px font");
    /* 消したフォントは選べない。 */
    r = frame_regs(frame, 0x1000 + UN + 7);
    r->rcx = (uint64_t)font1;
    check(pe_win32_dispatch(UN + 7, r) == 1,
          "DeleteObject deletes a font");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)font1;
    check(pe_win32_dispatch(UN + 1, r) == 0,
          "deleted font cannot be selected");

    /* 重なり: B (200,150) 300x200 が A の右下を覆う。
     * A の全面塗りは B の中へ届かず、B を壊すと A に
     * WM_PAINT が来て全面を塗れるようになる。 */
    uint64_t winB = create_app_window(frame, gsargs, 200, 150,
                                      300, 200);
    check(winB != 0 && winB != winA, "stage6 window B created");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winB;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = winB;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);
    r = frame_regs(frame, 0x1000 + UN + 0);
    r->rcx = 0x334455;
    int64_t brush6 = pe_win32_dispatch(UN + 0, r);
    check(brush6 != 0, "stage6 brush created");
    *(int32_t *)(arena + 8900 + 0) = 0;
    *(int32_t *)(arena + 8900 + 4) = 0;
    *(int32_t *)(arena + 8900 + 8) = 400;
    *(int32_t *)(arena + 8900 + 12) = 300;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush6;
    check(pe_win32_dispatch(17, r) == 1, "stage6 FillRect A");
    check(fill_covers(60, 50, 0x334455),
          "A painted where it is visible");
    check(!fill_covers(250, 200, 0x334455),
          "A did not paint under the overlapping B");
    check(!fill_seen(40, 30, 400, 300, 0x334455),
          "A fill was clipped (no single full fill)");
    destroy_app_window(frame, winB);
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = winB;
    check(pe_win32_dispatch(13, r) == 0, "B is gone");
    /* 露出した A に WM_PAINT が届く。 */
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1,
          "GetMessage after B destroyed");
    check(*(uint64_t *)(arena + 8500) == winA &&
              *(uint32_t *)(arena + 8508) == 0x0F,
          "exposed A received WM_PAINT");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush6;
    pe_win32_dispatch(17, r);
    check(fill_seen(40, 30, 400, 300, 0x334455),
          "A paints fully once B is gone");

    /* 手前へ上げる: C を重ねた後、A の見える部分を
     * クリックすると A が手前になり全面を塗れる。 */
    uint64_t winC = create_app_window(frame, gsargs, 200, 150,
                                      300, 200);
    check(winC != 0, "stage6 window C created");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winC;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = winC;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush6;
    pe_win32_dispatch(17, r);
    check(!fill_covers(250, 200, 0x334455),
          "A clipped again under C");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 60;
    ev.y = 50;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    /* マウスメッセージ (移動・押下・移動・解放) の
     * 後に、上がった A の WM_PAINT が来る。 */
    int saw_paint_a = 0;
    for (int k = 0; k < 6; k++) {
        r = frame_regs(frame, 0x1000 + 3);
        r->rcx = msgp;
        if (pe_win32_dispatch(3, r) != 1) {
            break;
        }
        if (*(uint64_t *)(arena + 8500) == winA &&
            *(uint32_t *)(arena + 8508) == 0x0F) {
            saw_paint_a = 1;
        }
    }
    check(saw_paint_a, "raised A received WM_PAINT");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush6;
    pe_win32_dispatch(17, r);
    check(fill_seen(40, 30, 400, 300, 0x334455),
          "A paints fully after being raised");
    destroy_app_window(frame, winC);
    destroy_app_window(frame, winA);

    /* ---- 段階 7: タイマー・クリップボード・窓配置・
     * 複数行 EDIT ---- */
    pe_io gpio7 = gpio;
    gpio7.tick_ms = fake_tick_ms;
    g_fake_tick = 100000;
    pe_set_context(&ginfo, &gpio7, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage7 class registered");
    uint64_t winW = create_app_window(frame, gsargs, 40, 30, 400,
                                      300);
    check(winW != 0, "stage7 window created");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    int64_t hdcW = pe_win32_dispatch(9, r);
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);

    /* タイマー: 期限が来るまで WM_TIMER は来ない。 */
    r = frame_regs(frame, 0x1000 + 22); /* SetTimer */
    r->rcx = winW;
    r->rdx = 42;
    r->r8 = 1000;
    r->r9 = 0;
    check(pe_win32_dispatch(22, r) == 42, "SetTimer returns the id");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    pe_win32_dispatch(3, r);
    check(pe_gui_pending() == PE_GUI_Y_WAIT,
          "no WM_TIMER before the elapse");
    pe_gui_clear_pending();
    g_fake_tick += 1000;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8500) == winW &&
              *(uint32_t *)(arena + 8508) == 0x113 &&
              *(uint64_t *)(arena + 8516) == 42 &&
              *(uint64_t *)(arena + 8524) == 0,
          "WM_TIMER delivered with the id, no proc");
    /* DispatchMessage → WndProc へ WM_TIMER が届く。 */
    r = frame_regs(frame, 0x1000 + 6);
    r->rcx = msgp;
    pe_win32_dispatch(6, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "WM_TIMER dispatched to the WndProc");
    pe_gui_call(&wp_addr, cargs);
    check(cargs[1] == 0x113 && cargs[2] == 42,
          "WndProc got WM_TIMER with the id");
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    pe_gui_clear_pending();
    /* 繰り返し発火し、KillTimer で止まる。 */
    g_fake_tick += 1000;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x113,
          "WM_TIMER repeats");
    r = frame_regs(frame, 0x1000 + 23); /* KillTimer */
    r->rcx = winW;
    r->rdx = 42;
    check(pe_win32_dispatch(23, r) == 1, "KillTimer stops the timer");
    check(pe_win32_dispatch(23, r) == 0, "KillTimer again fails");
    g_fake_tick += 5000;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    pe_win32_dispatch(3, r);
    check(pe_gui_pending() == PE_GUI_Y_WAIT,
          "no WM_TIMER after KillTimer");
    pe_gui_clear_pending();

    /* TIMERPROC 形式: DispatchMessage が直接呼ぶ。 */
    uint64_t timerproc = (uint64_t)(uintptr_t)(arena + 61000);
    r = frame_regs(frame, 0x1000 + 22);
    r->rcx = winW;
    r->rdx = 7;
    r->r8 = 1000;
    r->r9 = timerproc;
    check(pe_win32_dispatch(22, r) == 7, "SetTimer with a TIMERPROC");
    g_fake_tick += 1000;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x113 &&
              *(uint64_t *)(arena + 8524) == timerproc,
          "WM_TIMER carries the TIMERPROC in lParam");
    r = frame_regs(frame, 0x1000 + 6);
    r->rcx = msgp;
    pe_win32_dispatch(6, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "DispatchMessage calls the TIMERPROC");
    pe_gui_call(&wp_addr, cargs);
    check(wp_addr == timerproc && cargs[0] == winW &&
              cargs[1] == 0x113 && cargs[2] == 7 &&
              cargs[3] == (uint64_t)g_fake_tick,
          "TIMERPROC got (hwnd, WM_TIMER, id, tick)");
    cr = frame_regs(frame, 30);
    cr->r10 = 0;
    pe_wndproc_returned(cr);
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 23);
    r->rcx = winW;
    r->rdx = 7;
    check(pe_win32_dispatch(23, r) == 1, "KillTimer TIMERPROC timer");

    /* 窓なしタイマー: proc 必須、ID は自動採番。 */
    r = frame_regs(frame, 0x1000 + 22);
    r->rcx = 0;
    r->rdx = 0;
    r->r8 = 1000;
    r->r9 = 0;
    check(pe_win32_dispatch(22, r) == 0,
          "windowless timer without a proc fails");
    r = frame_regs(frame, 0x1000 + 22);
    r->rcx = 0;
    r->rdx = 0;
    r->r8 = 1000;
    r->r9 = timerproc;
    int64_t wlid = pe_win32_dispatch(22, r);
    check(wlid != 0, "windowless timer id assigned");
    g_fake_tick += 1000;
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8500) == 0 &&
              *(uint32_t *)(arena + 8508) == 0x113 &&
              *(uint64_t *)(arena + 8516) == (uint64_t)wlid,
          "windowless WM_TIMER has hwnd 0 and the assigned id");
    r = frame_regs(frame, 0x1000 + 23);
    r->rcx = 0;
    r->rdx = (uint64_t)wlid;
    check(pe_win32_dispatch(23, r) == 1, "KillTimer windowless");

    /* 窓が壊れると、その窓のタイマーも止まる。 */
    uint64_t winT = create_app_window(frame, gsargs, 500, 30, 120,
                                      100);
    r = frame_regs(frame, 0x1000 + 22);
    r->rcx = winT;
    r->rdx = 9;
    r->r8 = 1000;
    r->r9 = 0;
    check(pe_win32_dispatch(22, r) == 9, "SetTimer on doomed window");
    destroy_app_window(frame, winT);
    g_fake_tick += 3000;
    int saw_timer = 0;
    for (int k = 0; k < 4; k++) {
        r = frame_regs(frame, 0x1000 + 3);
        r->rcx = msgp;
        if (pe_win32_dispatch(3, r) != 1) {
            break;
        }
        if (*(uint32_t *)(arena + 8508) == 0x113) {
            saw_timer = 1;
        }
    }
    check(!saw_timer, "timer died with its window");
    pe_gui_clear_pending();

    /* クリップボード: 開く・書く・閉じる・読み戻す。 */
    r = frame_regs(frame, 0x1000 + 31); /* IsClipboardFormatAvailable */
    r->rcx = 1;
    check(pe_win32_dispatch(31, r) == 0, "clipboard empty at first");
    memcpy(arena + 9800, "clip-test", 10);
    r = frame_regs(frame, 0x1000 + 29); /* SetClipboardData */
    r->rcx = 1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9800);
    check(pe_win32_dispatch(29, r) == 0,
          "SetClipboardData needs OpenClipboard");
    r = frame_regs(frame, 0x1000 + 26); /* OpenClipboard */
    r->rcx = winW;
    check(pe_win32_dispatch(26, r) == 1, "OpenClipboard ok");
    check(pe_win32_dispatch(26, r) == 0, "OpenClipboard twice fails");
    r = frame_regs(frame, 0x1000 + 29);
    r->rcx = 1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9800);
    check(pe_win32_dispatch(29, r) != 0, "SetClipboardData CF_TEXT ok");
    r = frame_regs(frame, 0x1000 + 29);
    r->rcx = 2;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9800);
    check(pe_win32_dispatch(29, r) == 0,
          "SetClipboardData CF_BITMAP fails");
    r = frame_regs(frame, 0x1000 + 31);
    r->rcx = 1;
    check(pe_win32_dispatch(31, r) == 1, "CF_TEXT now available");
    r = frame_regs(frame, 0x1000 + 27); /* CloseClipboard */
    check(pe_win32_dispatch(27, r) == 1, "CloseClipboard ok");
    check(pe_win32_dispatch(27, r) == 0, "CloseClipboard twice fails");
    /* 元の文字列を書き換えても、写した内容は不変。 */
    memcpy(arena + 9800, "MUTATED!!", 10);
    r = frame_regs(frame, 0x1000 + 30); /* GetClipboardData */
    r->rcx = 1;
    int64_t clip = pe_win32_dispatch(30, r);
    check(clip != 0 &&
              strcmp((char *)(uintptr_t)clip, "clip-test") == 0,
          "GetClipboardData returns the copied text");
    r = frame_regs(frame, 0x1000 + 30);
    r->rcx = 2;
    check(pe_win32_dispatch(30, r) == 0,
          "GetClipboardData CF_BITMAP is empty");
    r = frame_regs(frame, 0x1000 + 26);
    r->rcx = winW;
    pe_win32_dispatch(26, r);
    r = frame_regs(frame, 0x1000 + 28); /* EmptyClipboard */
    check(pe_win32_dispatch(28, r) == 1, "EmptyClipboard ok");
    r = frame_regs(frame, 0x1000 + 31);
    r->rcx = 1;
    check(pe_win32_dispatch(31, r) == 0,
          "clipboard empty after EmptyClipboard");
    r = frame_regs(frame, 0x1000 + 27);
    pe_win32_dispatch(27, r);

    /* 窓の配置: MoveWindow で親子が連動する。 */
    gsargs[5] = 150;
    gsargs[6] = 1;
    r = frame_regs(frame, 0x1000 + 24); /* MoveWindow */
    r->rcx = winW;
    r->rdx = 100;
    r->r8 = 80;
    r->r9 = 200;
    check(pe_win32_dispatch(24, r) == 1, "MoveWindow ok");
    r = frame_regs(frame, 0x1000 + 32); /* GetWindowRect */
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    check(pe_win32_dispatch(32, r) == 1 &&
              *(int32_t *)(arena + 8900) == 100 &&
              *(int32_t *)(arena + 8904) == 80 &&
              *(int32_t *)(arena + 8908) == 300 &&
              *(int32_t *)(arena + 8912) == 230,
          "window moved to (100,80) 200x150");
    r = frame_regs(frame, 0x1000 + 24);
    r->rcx = 0x7777;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 10;
    check(pe_win32_dispatch(24, r) == 0,
          "MoveWindow with a bogus hwnd fails");
    memcpy(arena + 9850, "EDIT", 5);
    gsargs[5] = 10;
    gsargs[6] = 10;
    gsargs[7] = 100;
    gsargs[8] = 28;
    gsargs[9] = winW;
    gsargs[10] = 101;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9850);
    r->r8 = 0;
    r->r9 = 0x50000000ULL;
    int64_t ed1 = pe_win32_dispatch(1, r);
    check(ed1 != 0, "stage7 EDIT child created");
    gsargs[5] = 28;
    gsargs[6] = 1;
    r = frame_regs(frame, 0x1000 + 24);
    r->rcx = (uint64_t)ed1;
    r->rdx = 20;
    r->r8 = 30;
    r->r9 = 100;
    check(pe_win32_dispatch(24, r) == 1, "MoveWindow child ok");
    r = frame_regs(frame, 0x1000 + 32);
    r->rcx = (uint64_t)ed1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    pe_win32_dispatch(32, r);
    check(*(int32_t *)(arena + 8900) == 120 &&
              *(int32_t *)(arena + 8904) == 110,
          "child moved relative to the parent");
    gsargs[5] = 150;
    gsargs[6] = 1;
    r = frame_regs(frame, 0x1000 + 24);
    r->rcx = winW;
    r->rdx = 150;
    r->r8 = 100;
    r->r9 = 200;
    check(pe_win32_dispatch(24, r) == 1, "MoveWindow parent ok");
    r = frame_regs(frame, 0x1000 + 32);
    r->rcx = (uint64_t)ed1;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    pe_win32_dispatch(32, r);
    check(*(int32_t *)(arena + 8900) == 170 &&
              *(int32_t *)(arena + 8904) == 130,
          "child followed the parent move");

    /* SetWindowPos の z 順序で遮蔽が入れ替わる。 */
    uint64_t winB7 = create_app_window(frame, gsargs, 200, 150, 300,
                                      200);
    check(winB7 != 0, "stage7 window B created");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winB7;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = winB7;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    r = frame_regs(frame, 0x1000 + UN + 0); /* CreateSolidBrush */
    r->rcx = 0xABCDEF;
    int64_t brush7 = pe_win32_dispatch(UN + 0, r);
    *(int32_t *)(arena + 8900) = 0;
    *(int32_t *)(arena + 8904) = 0;
    *(int32_t *)(arena + 8908) = 200;
    *(int32_t *)(arena + 8912) = 150;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17); /* FillRect */
    r->rcx = (uint64_t)hdcW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush7;
    pe_win32_dispatch(17, r);
    check(!fill_covers(250, 180, 0xABCDEF),
          "W clipped under B before the z change");
    gsargs[5] = 0;
    gsargs[6] = 0;
    gsargs[7] = 0x0001 | 0x0002; /* SWP_NOSIZE | SWP_NOMOVE */
    r = frame_regs(frame, 0x1000 + 25); /* SetWindowPos */
    r->rcx = winB7;
    r->rdx = 1; /* HWND_BOTTOM */
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(25, r) == 1, "SetWindowPos HWND_BOTTOM ok");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8500) == winW &&
              *(uint32_t *)(arena + 8508) == 0x0F,
          "exposed W received WM_PAINT after B went bottom");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush7;
    pe_win32_dispatch(17, r);
    check(fill_covers(250, 180, 0xABCDEF),
          "W paints the overlap after B went bottom");
    gsargs[7] = 0x0001 | 0x0002;
    r = frame_regs(frame, 0x1000 + 25);
    r->rcx = winB7;
    r->rdx = 0; /* HWND_TOP */
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(25, r) == 1, "SetWindowPos HWND_TOP ok");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush7;
    pe_win32_dispatch(17, r);
    check(!fill_covers(250, 180, 0xABCDEF),
          "W clipped again after B back on top");
    /* SWP_NOMOVE で大きさだけ変える。 */
    gsargs[5] = 260;
    gsargs[6] = 180;
    gsargs[7] = 0x0002 | 0x0004; /* SWP_NOMOVE | SWP_NOZORDER */
    r = frame_regs(frame, 0x1000 + 25);
    r->rcx = winW;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(25, r) == 1, "SetWindowPos resize ok");
    r = frame_regs(frame, 0x1000 + 14); /* GetClientRect */
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    pe_win32_dispatch(14, r);
    check(*(int32_t *)(arena + 8908) == 260 &&
              *(int32_t *)(arena + 8912) == 180,
          "window resized to 260x180");
    r = frame_regs(frame, 0x1000 + 32);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    pe_win32_dispatch(32, r);
    check(*(int32_t *)(arena + 8900) == 150 &&
              *(int32_t *)(arena + 8904) == 100,
          "position kept by SWP_NOMOVE");
    /* SWP_HIDEWINDOW で隠すと遮蔽しなくなる。 */
    gsargs[5] = 0;
    gsargs[6] = 0;
    gsargs[7] = 0x0001 | 0x0002 | 0x0004 | 0x0080;
    r = frame_regs(frame, 0x1000 + 25);
    r->rcx = winB7;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(25, r) == 1, "SetWindowPos hide ok");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    *(int32_t *)(arena + 8900) = 0;
    *(int32_t *)(arena + 8904) = 0;
    *(int32_t *)(arena + 8908) = 260;
    *(int32_t *)(arena + 8912) = 180;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 17);
    r->rcx = (uint64_t)hdcW;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8900);
    r->r8 = (uint64_t)brush7;
    pe_win32_dispatch(17, r);
    check(fill_covers(250, 180, 0xABCDEF),
          "hidden B no longer occludes W");
    gsargs[7] = 0x0001 | 0x0002 | 0x0004 | 0x0040; /* SHOWWINDOW */
    r = frame_regs(frame, 0x1000 + 25);
    r->rcx = winB7;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(25, r) == 1, "SetWindowPos show ok");
    destroy_app_window(frame, winB7);

    /* 子窓同士の z 順序 (重なる STATIC 2 つ)。 */
    memcpy(arena + 9900, "STATIC", 7);
    memcpy(arena + 9950, "S1", 3);
    gsargs[5] = 10;
    gsargs[6] = 100;
    gsargs[7] = 100;
    gsargs[8] = 28;
    gsargs[9] = winW;
    gsargs[10] = 201;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9900);
    r->r8 = (uint64_t)(uintptr_t)(arena + 9950);
    r->r9 = 0x50000000ULL;
    int64_t st1 = pe_win32_dispatch(1, r);
    check(st1 != 0, "stage7 STATIC 1 created");
    memcpy(arena + 9950, "S2", 3);
    gsargs[5] = 50;
    gsargs[10] = 202;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9900);
    r->r8 = (uint64_t)(uintptr_t)(arena + 9950);
    r->r9 = 0x50000000ULL;
    int64_t st2 = pe_win32_dispatch(1, r);
    check(st2 != 0, "stage7 STATIC 2 created");
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 15); /* SetWindowTextA */
    r->rcx = (uint64_t)st2;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9950);
    pe_win32_dispatch(15, r);
    check(fill_covers(220, 210, 0xF0F0F0),
          "front STATIC paints the overlap");
    gsargs[5] = 0;
    gsargs[6] = 0;
    gsargs[7] = 0x0001 | 0x0002;
    r = frame_regs(frame, 0x1000 + 25);
    r->rcx = (uint64_t)st1;
    r->rdx = 0; /* HWND_TOP */
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(25, r) == 1,
          "SetWindowPos child HWND_TOP ok");
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 15);
    r->rcx = (uint64_t)st2;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9950);
    pe_win32_dispatch(15, r);
    check(!fill_covers(220, 210, 0xF0F0F0),
          "raised sibling now occludes the repaint");

    /* 複数行 EDIT: Enter で改行、上下でキャレット移動。 */
    uint64_t winM = create_app_window(frame, gsargs, 40, 340, 400,
                                      120);
    check(winM != 0, "stage7 multiline parent created");
    r = frame_regs(frame, 0x1000 + 9);
    r->rcx = winM;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(9, r);
    r = frame_regs(frame, 0x1000 + 10);
    r->rcx = winM;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);
    gsargs[5] = 10;
    gsargs[6] = 10;
    gsargs[7] = 220;
    gsargs[8] = 68;
    gsargs[9] = winM;
    gsargs[10] = 105;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9850);
    r->r8 = 0;
    r->r9 = 0x50000004ULL; /* CHILD | VISIBLE | ES_MULTILINE */
    int64_t edm = pe_win32_dispatch(1, r);
    check(edm != 0, "multiline EDIT created");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 60;
    ev.y = 360;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    const char type_seq[5] = {'a', 'b', '\r', 'c', 'd'};
    for (int k = 0; k < 5; k++) {
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_KEY;
        ev.vk = (uint8_t)(type_seq[k] == '\r'
                              ? 0x0D
                              : (uint8_t)(type_seq[k] - 'a' + 'A'));
        ev.ch = (uint8_t)type_seq[k];
        pe_gui_push_input(&ev);
    }
    r = frame_regs(frame, 0x1000 + 16); /* GetWindowTextA */
    r->rcx = (uint64_t)edm;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 64;
    check(pe_win32_dispatch(16, r) == 6 &&
              strcmp((char *)(arena + 9400), "ab\r\ncd") == 0,
          "multiline text reads back with CRLF");
    r = frame_regs(frame, 0x1000 + 18); /* SendMessageA */
    r->rcx = (uint64_t)edm;
    r->rdx = 0x000E; /* WM_GETTEXTLENGTH */
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(18, r) == 6,
          "WM_GETTEXTLENGTH counts CRLF");
    /* Up → 1 行目、'X' で "abX"、Down → 2 行目末尾に 'Y'、
     * Backspace で消す。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x26; /* VK_UP */
    ev.ch = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 'X';
    ev.ch = 'X';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edm;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 64;
    check(pe_win32_dispatch(16, r) == 7 &&
              strcmp((char *)(arena + 9400), "abX\r\ncd") == 0,
          "Up moved the caret to line 1");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x28; /* VK_DOWN */
    ev.ch = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 'Y';
    ev.ch = 'Y';
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x08; /* VK_BACK */
    ev.ch = 0x08;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edm;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 64;
    check(pe_win32_dispatch(16, r) == 7 &&
              strcmp((char *)(arena + 9400), "abX\r\ncd") == 0,
          "Down + insert + backspace round trip");
    /* EN_CHANGE は文字が変わった 8 回だけ届く
     * (a, b, Enter, c, d, X, Y, Backspace)。 */
    int en_count = 0;
    for (int k = 0; k < 16; k++) {
        r = frame_regs(frame, 0x1000 + 3);
        r->rcx = msgp;
        if (pe_win32_dispatch(3, r) != 1) {
            break;
        }
        if (*(uint64_t *)(arena + 8500) == winM &&
            *(uint32_t *)(arena + 8508) == 0x111 &&
            ((*(uint64_t *)(arena + 8516) >> 16) & 0xFFFF) ==
                0x300 &&
            (*(uint64_t *)(arena + 8516) & 0xFFFF) == 105) {
            en_count++;
        }
    }
    check(en_count == 8, "EN_CHANGE fired once per text change");
    pe_gui_clear_pending();
    /* WM_SETTEXT は "\r\n" を畳んで保持する。 */
    memcpy(arena + 9400, "x\r\ny", 5);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edm;
    r->rdx = 0x000C; /* WM_SETTEXT */
    r->r8 = 0;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9400);
    check(pe_win32_dispatch(18, r) == 1, "WM_SETTEXT multiline ok");
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edm;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 64;
    check(pe_win32_dispatch(16, r) == 4 &&
              strcmp((char *)(arena + 9400), "x\r\ny") == 0,
          "WM_SETTEXT CRLF folded and expanded");

    /* ---- 段階 8: スクロールバー・ダイアログ補助・
     * 有効化・小物 ---- */
    pe_io gpio8 = gpio;
    gpio8.tick_ms = fake_tick_ms;
    g_fake_tick = 200000;
    pe_set_context(&ginfo, &gpio8, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage8 class registered");
    uint64_t winS = create_app_window(frame, gsargs, 40, 30, 480,
                                      340);
    check(winS != 0, "stage8 window created");
    /* 水平スクロールバー (10,10) 200x20、ID 201。 */
    int64_t sb = create_child(frame, gsargs, winS, "SCROLLBAR",
                              NULL, 0x50000000, 10, 10, 200, 20,
                              201);
    check(sb != 0, "SCROLLBAR child created by name");
    check(pe_gui_pending() == PE_GUI_Y_NONE,
          "scrollbar creation does not yield");
    /* アトム 0x84 でも作れる (縦バー (440,10) 20x200、
     * ID 206)。 */
    gsargs[5] = 440;
    gsargs[6] = 10;
    gsargs[7] = 20;
    gsargs[8] = 200;
    gsargs[9] = winS;
    gsargs[10] = 206;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = 0x84;
    r->r8 = 0;
    r->r9 = 0x50000001ULL; /* WS_CHILD|WS_VISIBLE|SBS_VERT */
    int64_t sbv = pe_win32_dispatch(1, r);
    check(sbv != 0, "SCROLLBAR child created by atom");
    /* 既定の範囲と位置。 */
    int32_t *i32p = (int32_t *)(arena + 9600);
    r = frame_regs(frame, 0x1000 + 36); /* GetScrollPos */
    r->rcx = (uint64_t)sb;
    r->rdx = 2; /* SB_CTL */
    check(pe_win32_dispatch(36, r) == 0,
          "scroll pos defaults to 0");
    r = frame_regs(frame, 0x1000 + 34); /* GetScrollRange */
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = (uint64_t)(uintptr_t)i32p;
    r->r9 = (uint64_t)(uintptr_t)(i32p + 1);
    check(pe_win32_dispatch(34, r) == 1 && i32p[0] == 0 &&
              i32p[1] == 100,
          "scroll range defaults to 0..100");
    /* 範囲の設定と読み戻し。 */
    r = frame_regs(frame, 0x1000 + 33); /* SetScrollRange */
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = 0;
    r->r9 = 50;
    gsargs[5] = 1;
    check(pe_win32_dispatch(33, r) == 1, "SetScrollRange ok");
    r = frame_regs(frame, 0x1000 + 34);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = (uint64_t)(uintptr_t)i32p;
    r->r9 = (uint64_t)(uintptr_t)(i32p + 1);
    check(pe_win32_dispatch(34, r) == 1 && i32p[0] == 0 &&
              i32p[1] == 50,
          "scroll range read back 0..50");
    /* 位置: 旧位置が返り、範囲外は丸められる。 */
    r = frame_regs(frame, 0x1000 + 35); /* SetScrollPos */
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = 20;
    r->r9 = 1;
    check(pe_win32_dispatch(35, r) == 0,
          "SetScrollPos returns previous 0");
    r = frame_regs(frame, 0x1000 + 35);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = 999;
    r->r9 = 1;
    check(pe_win32_dispatch(35, r) == 20,
          "SetScrollPos returns previous 20");
    r = frame_regs(frame, 0x1000 + 36);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    check(pe_win32_dispatch(36, r) == 50,
          "scroll pos clamped to the max");
    /* SetScrollInfo: ページ量でつまみの大きさが決まる。
     * 矢印 20、軌道 160、ページ 10/51 で長さ 31、実効
     * 最大 41、位置 20 で開始は相対 82 → 絶対 (132,40)。 */
    int32_t *si = (int32_t *)(arena + 9620);
    si[0] = 28;
    si[1] = 0x7; /* SIF_RANGE | SIF_PAGE | SIF_POS */
    si[2] = 0;
    si[3] = 50;
    si[4] = 10;
    si[5] = 20;
    si[6] = 0;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 37); /* SetScrollInfo */
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = (uint64_t)(uintptr_t)si;
    r->r9 = 1;
    check(pe_win32_dispatch(37, r) == 20,
          "SetScrollInfo returns the pos");
    check(fill_seen(132, 40, 31, 20, 0xC8C8C8),
          "thumb sized by page and placed by pos");
    si[1] = 0x17; /* + SIF_TRACKPOS */
    si[2] = si[3] = si[4] = si[5] = si[6] = -1;
    r = frame_regs(frame, 0x1000 + 38); /* GetScrollInfo */
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = (uint64_t)(uintptr_t)si;
    check(pe_win32_dispatch(38, r) == 1 && si[2] == 0 &&
              si[3] == 50 && si[4] == 10 && si[5] == 20 &&
              si[6] == 20,
          "GetScrollInfo reads range/page/pos/trackpos");
    /* 窓自体のバーとアプリ窓宛は目に見える失敗。 */
    r = frame_regs(frame, 0x1000 + 35);
    r->rcx = (uint64_t)sb;
    r->rdx = 0; /* SB_HORZ */
    r->r8 = 5;
    r->r9 = 1;
    check(pe_win32_dispatch(35, r) == 0,
          "SB_HORZ on a control fails visibly");
    r = frame_regs(frame, 0x1000 + 36);
    r->rcx = winS;
    r->rdx = 2;
    check(pe_win32_dispatch(36, r) == 0,
          "GetScrollPos on an app window fails");
    /* SBM_* メッセージ経由でも同じ状態を触れる。 */
    r = frame_regs(frame, 0x1000 + 18); /* SendMessageA */
    r->rcx = (uint64_t)sb;
    r->rdx = 0xE0; /* SBM_SETPOS */
    r->r8 = 5;
    r->r9 = 1;
    check(pe_win32_dispatch(18, r) == 20,
          "SBM_SETPOS returns previous pos");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)sb;
    r->rdx = 0xE1; /* SBM_GETPOS */
    check(pe_win32_dispatch(18, r) == 5, "SBM_GETPOS reads");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)sb;
    r->rdx = 0xE3; /* SBM_GETRANGE */
    r->r8 = (uint64_t)(uintptr_t)i32p;
    r->r9 = (uint64_t)(uintptr_t)(i32p + 1);
    check(pe_win32_dispatch(18, r) == 1 && i32p[0] == 0 &&
              i32p[1] == 50,
          "SBM_GETRANGE writes min/max");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)sb;
    r->rdx = 0xE2; /* SBM_SETRANGE */
    r->r8 = 10;
    r->r9 = 50;
    check(pe_win32_dispatch(18, r) == 1, "SBM_SETRANGE ok");
    r = frame_regs(frame, 0x1000 + 36);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    check(pe_win32_dispatch(36, r) == 10,
          "pos clamped up to the new min");
    /* クリック試験用に 範囲 0..50・ページ無し・位置 20
     * へ戻す。つまみは相対 76 から長さ 20。 */
    r = frame_regs(frame, 0x1000 + 33);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = 0;
    r->r9 = 50;
    gsargs[5] = 1;
    pe_win32_dispatch(33, r);
    si[0] = 28;
    si[1] = 0x2; /* SIF_PAGE */
    si[4] = 0;
    r = frame_regs(frame, 0x1000 + 37);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = (uint64_t)(uintptr_t)si;
    r->r9 = 0;
    pe_win32_dispatch(37, r);
    r = frame_regs(frame, 0x1000 + 35);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    r->r8 = 20;
    r->r9 = 1;
    pe_win32_dispatch(35, r);
    /* 右矢印クリック → WM_HSCROLL / SB_LINERIGHT。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 240;
    ev.y = 50;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1, "GetMessage WM_HSCROLL");
    check(*(uint64_t *)(arena + 8500) == winS &&
              *(uint32_t *)(arena + 8508) == 0x114 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 1 &&
              *(uint64_t *)(arena + 8524) == (uint64_t)sb,
          "right arrow sent SB_LINERIGHT with the handle");
    /* コントロールは自分では位置を動かさない。 */
    r = frame_regs(frame, 0x1000 + 36);
    r->rcx = (uint64_t)sb;
    r->rdx = 2;
    check(pe_win32_dispatch(36, r) == 20,
          "click alone does not move the pos");
    /* 左矢印 → SB_LINELEFT (0)。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 60;
    ev.y = 50;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x114 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 0,
          "left arrow sent SB_LINELEFT");
    /* つまみの右の軌道 → SB_PAGERIGHT (3)。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 200;
    ev.y = 50;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x114 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 3,
          "track click sent SB_PAGERIGHT");
    /* つまみ (絶対 126..146) を +40px ドラッグする:
     * THUMBTRACK (位置 34) → THUMBPOSITION →
     * ENDSCROLL の順に届く。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 136;
    ev.y = 50;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.x = 176;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x114 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 5 &&
              ((*(uint64_t *)(arena + 8516) >> 16) & 0xFFFF) ==
                  34,
          "drag sent SB_THUMBTRACK with the new pos");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 4 &&
              ((*(uint64_t *)(arena + 8516) >> 16) & 0xFFFF) ==
                  34,
          "drag end sent SB_THUMBPOSITION");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 8,
          "drag end sent SB_ENDSCROLL");
    /* 縦バーの下矢印 → WM_VSCROLL / SB_LINEDOWN。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 490;
    ev.y = 230;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8500) == winS &&
              *(uint32_t *)(arena + 8508) == 0x115 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 1 &&
              *(uint64_t *)(arena + 8524) == (uint64_t)sbv,
          "vertical bar sent WM_VSCROLL SB_LINEDOWN");

    /* ---- ダイアログ補助 ---- */
    int64_t ed8 = create_child(frame, gsargs, winS, "EDIT", NULL,
                               0x50000000, 10, 50, 160, 28, 202);
    int64_t bt8 = create_child(frame, gsargs, winS, "BUTTON",
                               "GO", 0x50000000, 10, 90, 100, 28,
                               203);
    check(ed8 != 0 && bt8 != 0, "stage8 dialog children made");
    r = frame_regs(frame, 0x1000 + 39); /* GetDlgItem */
    r->rcx = winS;
    r->rdx = 201;
    check(pe_win32_dispatch(39, r) == sb,
          "GetDlgItem finds the scrollbar");
    r = frame_regs(frame, 0x1000 + 39);
    r->rcx = winS;
    r->rdx = 999;
    check(pe_win32_dispatch(39, r) == 0,
          "GetDlgItem misses an unknown id");
    memcpy(arena + 9400, "abc", 4);
    r = frame_regs(frame, 0x1000 + 40); /* SetDlgItemTextA */
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)(arena + 9400);
    check(pe_win32_dispatch(40, r) == 1, "SetDlgItemTextA ok");
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 41); /* GetDlgItemTextA */
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)(arena + 9400);
    r->r9 = 32;
    check(pe_win32_dispatch(41, r) == 3 &&
              strcmp((char *)(arena + 9400), "abc") == 0,
          "GetDlgItemTextA reads back");
    r = frame_regs(frame, 0x1000 + 42); /* SetDlgItemInt */
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(int64_t)-123;
    r->r9 = 1;
    check(pe_win32_dispatch(42, r) == 1, "SetDlgItemInt ok");
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 41);
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)(arena + 9400);
    r->r9 = 32;
    check(pe_win32_dispatch(41, r) == 4 &&
              strcmp((char *)(arena + 9400), "-123") == 0,
          "SetDlgItemInt wrote -123");
    uint32_t *trans = (uint32_t *)(arena + 9660);
    *trans = 0;
    r = frame_regs(frame, 0x1000 + 43); /* GetDlgItemInt */
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)trans;
    r->r9 = 1;
    check((int32_t)pe_win32_dispatch(43, r) == -123 &&
              *trans == 1,
          "GetDlgItemInt parses -123");
    memcpy(arena + 9400, "abc", 4);
    r = frame_regs(frame, 0x1000 + 40);
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)(arena + 9400);
    pe_win32_dispatch(40, r);
    *trans = 9;
    r = frame_regs(frame, 0x1000 + 43);
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)trans;
    r->r9 = 1;
    check(pe_win32_dispatch(43, r) == 0 && *trans == 0,
          "GetDlgItemInt rejects non-numeric text");
    r = frame_regs(frame, 0x1000 + 42);
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = 4000000000ULL;
    r->r9 = 0;
    check(pe_win32_dispatch(42, r) == 1,
          "SetDlgItemInt unsigned ok");
    *trans = 0;
    r = frame_regs(frame, 0x1000 + 43);
    r->rcx = winS;
    r->rdx = 202;
    r->r8 = (uint64_t)(uintptr_t)trans;
    r->r9 = 0;
    check(pe_win32_dispatch(43, r) == 4000000000LL &&
              *trans == 1,
          "GetDlgItemInt parses a large unsigned value");

    /* ---- EnableWindow ---- */
    r = frame_regs(frame, 0x1000 + 44); /* EnableWindow */
    r->rcx = (uint64_t)bt8;
    r->rdx = 0;
    check(pe_win32_dispatch(44, r) == 0,
          "EnableWindow disable: was enabled");
    r = frame_regs(frame, 0x1000 + 45); /* IsWindowEnabled */
    r->rcx = (uint64_t)bt8;
    check(pe_win32_dispatch(45, r) == 0,
          "IsWindowEnabled reports disabled");
    check(fill_seen(50, 120, 100, 28, 0xE0E0E0),
          "disabled button painted dimmed");
    /* キューを空にしてからクリックし、BN_CLICKED が
     * 来ないことを確かめる。 */
    for (int k = 0; k < 8; k++) {
        r = frame_regs(frame, 0x1000 + 3);
        r->rcx = msgp;
        if (pe_win32_dispatch(3, r) != 1) {
            break;
        }
    }
    pe_gui_clear_pending();
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 100;
    ev.y = 134;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    int clicked8 = 0;
    for (int k = 0; k < 8; k++) {
        r = frame_regs(frame, 0x1000 + 3);
        r->rcx = msgp;
        if (pe_win32_dispatch(3, r) != 1) {
            break;
        }
        if (*(uint32_t *)(arena + 8508) == 0x111 &&
            (*(uint64_t *)(arena + 8516) & 0xFFFF) == 203) {
            clicked8 = 1;
        }
    }
    pe_gui_clear_pending();
    check(!clicked8, "disabled button ignores clicks");
    r = frame_regs(frame, 0x1000 + 44);
    r->rcx = (uint64_t)bt8;
    r->rdx = 1;
    check(pe_win32_dispatch(44, r) == 1,
          "EnableWindow enable: was disabled");
    r = frame_regs(frame, 0x1000 + 45);
    r->rcx = (uint64_t)bt8;
    check(pe_win32_dispatch(45, r) == 1,
          "IsWindowEnabled reports enabled");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 100;
    ev.y = 134;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 203 &&
              *(uint64_t *)(arena + 8524) == (uint64_t)bt8,
          "re-enabled button clicks again");
    /* 親を無効にすると子も無効になる。 */
    r = frame_regs(frame, 0x1000 + 44);
    r->rcx = winS;
    r->rdx = 0;
    check(pe_win32_dispatch(44, r) == 0, "disable the parent");
    r = frame_regs(frame, 0x1000 + 45);
    r->rcx = (uint64_t)bt8;
    check(pe_win32_dispatch(45, r) == 0,
          "child of a disabled parent is disabled");
    r = frame_regs(frame, 0x1000 + 44);
    r->rcx = winS;
    r->rdx = 1;
    check(pe_win32_dispatch(44, r) == 1, "re-enable the parent");

    /* ---- 小物 ---- */
    r = frame_regs(frame, 0x1000 + 46); /* GetWindowTextLengthA */
    r->rcx = (uint64_t)ed8;
    check(pe_win32_dispatch(46, r) == 10,
          "GetWindowTextLengthA counts the text");
    r = frame_regs(frame, 0x1000 + 47); /* IsWindowVisible */
    r->rcx = winS;
    check(pe_win32_dispatch(47, r) == 1,
          "IsWindowVisible on the parent");
    r = frame_regs(frame, 0x1000 + 2); /* ShowWindow: hide */
    r->rcx = (uint64_t)sb;
    r->rdx = 0;
    pe_win32_dispatch(2, r);
    r = frame_regs(frame, 0x1000 + 47);
    r->rcx = (uint64_t)sb;
    check(pe_win32_dispatch(47, r) == 0,
          "hidden child is not visible");
    r = frame_regs(frame, 0x1000 + 2);
    r->rcx = (uint64_t)sb;
    r->rdx = 5;
    pe_win32_dispatch(2, r);
    r = frame_regs(frame, 0x1000 + 47);
    r->rcx = (uint64_t)sb;
    check(pe_win32_dispatch(47, r) == 1,
          "shown child is visible again");
    r = frame_regs(frame, 0x1000 + 48); /* GetParent */
    r->rcx = (uint64_t)sb;
    check(pe_win32_dispatch(48, r) == (int64_t)winS,
          "GetParent returns the parent");
    r = frame_regs(frame, 0x1000 + 48);
    r->rcx = winS;
    check(pe_win32_dispatch(48, r) == 0,
          "GetParent of a top window is 0");
    /* 子は sb, sbv, ed8, bt8 の順に作ったので、作成連番
     * が大きい bt8 が一番手前。 */
    r = frame_regs(frame, 0x1000 + 49); /* GetWindow */
    r->rcx = winS;
    r->rdx = 5; /* GW_CHILD */
    check(pe_win32_dispatch(49, r) == bt8,
          "GW_CHILD returns the frontmost child");
    r = frame_regs(frame, 0x1000 + 49);
    r->rcx = (uint64_t)bt8;
    r->rdx = 2; /* GW_HWNDNEXT */
    check(pe_win32_dispatch(49, r) == ed8,
          "GW_HWNDNEXT walks down the sibling order");
    r = frame_regs(frame, 0x1000 + 49);
    r->rcx = (uint64_t)sb;
    r->rdx = 3; /* GW_HWNDPREV */
    check(pe_win32_dispatch(49, r) == sbv,
          "GW_HWNDPREV walks up the sibling order");
    r = frame_regs(frame, 0x1000 + 49);
    r->rcx = winS;
    r->rdx = 4; /* GW_OWNER */
    check(pe_win32_dispatch(49, r) == 0,
          "GW_OWNER is 0 in this layer");
    r = frame_regs(frame, 0x1000 + 49);
    r->rcx = winS;
    r->rdx = 99;
    check(pe_win32_dispatch(49, r) == 0,
          "unknown GetWindow command fails");
    destroy_app_window(frame, winS);

    /* ---- 段階 9: ダイアログテンプレートと EDIT
     * メッセージ ---- */
    pe_io gpio9 = gpio;
    gpio9.tick_ms = fake_tick_ms;
    g_fake_tick = 300000;
    /* 段階 9 の文脈: USER32 全 58 件 (GDI は無し)。 */
    pe_info ginfo9;
    memset(&ginfo9, 0, sizeof(ginfo9));
    ginfo9.image_base = 0x140000000ULL;
    for (int i = 0; i < UNALL; i++) {
        memcpy(ginfo9.imports[i].dll, "USER32.dll", 11);
        memcpy(ginfo9.imports[i].func, UNAMES[i],
               strlen(UNAMES[i]) + 1);
    }
    ginfo9.import_count = UNALL;
    for (int i = 0; i < UNALL; i++) {
        check(pe_import_supported(&ginfo9.imports[i]),
              "stage 9 GUI import recognised");
    }
    pe_set_context(&ginfo9, &gpio9, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage9 class registered");
    uint64_t win9 = create_app_window(frame, gsargs, 40, 30, 480,
                                      340);
    check(win9 != 0, "stage9 window created");
    uint8_t *tmpl = arena + 20000;
    uint64_t dlgproc = (uint64_t)(uintptr_t)(arena + 60000);
    uint64_t wp9;
    uint64_t ca9[4];
    uint64_t take_res = 0;
    compat_regs *cr9;
    int32_t *rc9 = (int32_t *)(arena + 9700);

    /* --- モーダル: DialogBoxParamA --- */
    build_dlg_tmpl(tmpl, 0);
    gsargs[5] = 0x1234; /* dwInitParam */
    r = frame_regs(frame, 0x1000 + 50); /* DialogBoxParamA */
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win9;
    r->r9 = dlgproc;
    pe_win32_dispatch(50, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "DialogBox yields to deliver WM_INITDIALOG");
    pe_gui_call(&wp9, ca9);
    uint64_t dlgH = ca9[0];
    check(ca9[1] == 0x110, "first delivery is WM_INITDIALOG");
    check(ca9[3] == 0x1234,
          "WM_INITDIALOG lParam is the init param");
    r = frame_regs(frame, 0x1000 + 39); /* GetDlgItem */
    r->rcx = dlgH;
    r->rdx = 101;
    int64_t edH = pe_win32_dispatch(39, r);
    check(edH != 0 && (uint64_t)edH == ca9[2],
          "WM_INITDIALOG wParam is the first control");
    r = frame_regs(frame, 0x1000 + 39);
    r->rcx = dlgH;
    r->rdx = 102;
    int64_t lbH = pe_win32_dispatch(39, r);
    check(lbH != 0, "GetDlgItem finds the dialog LISTBOX");
    /* WM_INITDIALOG の処理中: 項目へ文字を入れ、リストへ
     * 項目を足す。 */
    memcpy(arena + 9400, "init", 5);
    r = frame_regs(frame, 0x1000 + 40); /* SetDlgItemTextA */
    r->rcx = dlgH;
    r->rdx = 101;
    r->r8 = (uint64_t)(uintptr_t)(arena + 9400);
    check(pe_win32_dispatch(40, r) == 1,
          "SetDlgItemTextA in WM_INITDIALOG");
    memcpy(arena + 9400, "one", 4);
    r = frame_regs(frame, 0x1000 + 18); /* SendMessageA */
    r->rcx = (uint64_t)lbH;
    r->rdx = 0x180; /* LB_ADDSTRING */
    r->r8 = 0;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9400);
    check(pe_win32_dispatch(18, r) == 0,
          "LB_ADDSTRING in the dialog");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_DIALOGBOX,
          "DialogBox waits modally after WM_INITDIALOG");
    pe_gui_clear_pending();
    /* 形状: 8pt → F=16 → 1 単位 2px。ダイアログ
     * (10,10) 100x60 → (20,20) 200x120、EDIT 相対
     * (40,5) 50x9 → 絶対 (100,30) 100x18。 */
    r = frame_regs(frame, 0x1000 + 32); /* GetWindowRect */
    r->rcx = dlgH;
    r->rdx = (uint64_t)(uintptr_t)rc9;
    check(pe_win32_dispatch(32, r) == 1 && rc9[0] == 20 &&
              rc9[1] == 20 && rc9[2] == 220 && rc9[3] == 140,
          "dialog rect converted from units (font 8pt)");
    r = frame_regs(frame, 0x1000 + 32);
    r->rcx = (uint64_t)edH;
    r->rdx = (uint64_t)(uintptr_t)rc9;
    check(pe_win32_dispatch(32, r) == 1 && rc9[0] == 100 &&
              rc9[1] == 30 && rc9[2] == 200 && rc9[3] == 48,
          "EDIT item rect converted from units");
    check(fill_seen(20, 20, 200, 120, 0xF0F0F0),
          "dialog background painted in the face color");
    /* リストボックスの 1 行目をクリック → 選択通知が
     * DlgProc へ CALL_AGAIN で届く。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 150;
    ev.y = 65;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "listbox click queued a dialog delivery");
    pe_gui_call(&wp9, ca9);
    check(ca9[0] == dlgH && ca9[1] == 0x111 &&
              (ca9[2] & 0xFFFF) == 102 &&
              ((ca9[2] >> 16) & 0xFFFF) == 1 &&
              ca9[3] == (uint64_t)lbH,
          "WM_COMMAND LBN_SELCHANGE delivered to DlgProc");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_DIALOGBOX,
          "dialog waits again after the notification");
    pe_gui_clear_pending();
    /* フォーカス中の EDIT へキー → 文字が入り、
     * EN_CHANGE が DlgProc へ届く (リストボックスを
     * 触ったので、まず EDIT をクリックしてフォーカス
     * を戻す。キャレットは末尾のまま)。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 150;
    ev.y = 39;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x5A;
    ev.ch = 'Z';
    pe_gui_push_input(&ev);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 41); /* GetDlgItemTextA */
    r->rcx = dlgH;
    r->rdx = 101;
    r->r8 = (uint64_t)(uintptr_t)(arena + 9400);
    r->r9 = 32;
    check(pe_win32_dispatch(41, r) == 5 &&
              strcmp((char *)(arena + 9400), "initZ") == 0,
          "typing reached the dialog EDIT");
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "EN_CHANGE queued a dialog delivery");
    pe_gui_call(&wp9, ca9);
    check(ca9[1] == 0x111 && (ca9[2] & 0xFFFF) == 101 &&
              ((ca9[2] >> 16) & 0xFFFF) == 0x300,
          "WM_COMMAND EN_CHANGE delivered to DlgProc");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    pe_gui_clear_pending();
    /* OK をクリック → BN_CLICKED が届き、その処理の
     * 中で EndDialog(42) すると DialogBox が 42 で
     * 戻る。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 185;
    ev.y = 128;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "OK click queued a dialog delivery");
    pe_gui_call(&wp9, ca9);
    check(ca9[1] == 0x111 && (ca9[2] & 0xFFFF) == 1,
          "WM_COMMAND IDOK delivered to DlgProc");
    r = frame_regs(frame, 0x1000 + 54); /* EndDialog */
    r->rcx = dlgH;
    r->rdx = 42;
    check(pe_win32_dispatch(54, r) == 1, "EndDialog accepted");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 42,
          "DialogBox returns the EndDialog value");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 13); /* IsWindow */
    r->rcx = dlgH;
    check(pe_win32_dispatch(13, r) == 0,
          "dialog window is gone after EndDialog");

    /* --- 失敗するテンプレート --- */
    for (int kind = 1; kind <= 3; kind++) {
        build_dlg_tmpl(tmpl, kind);
        gsargs[5] = 0;
        r = frame_regs(frame, 0x1000 + 50);
        r->rcx = 0;
        r->rdx = (uint64_t)(uintptr_t)tmpl;
        r->r8 = win9;
        r->r9 = dlgproc;
        check(pe_win32_dispatch(50, r) == -1 &&
                  pe_gui_pending() == PE_GUI_Y_NONE,
              "unsupported template fails visibly");
    }
    /* 資源 ID はこの層では解決できない。 */
    r = frame_regs(frame, 0x1000 + 50);
    r->rcx = 0;
    r->rdx = 101;
    r->r8 = win9;
    r->r9 = dlgproc;
    check(pe_win32_dispatch(50, r) == -1 &&
              pe_gui_pending() == PE_GUI_Y_NONE,
          "resource-id template fails visibly");

    /* --- フォント無し: 既定 F=16、項目無し --- */
    build_dlg_tmpl(tmpl, 5);
    gsargs[5] = 0;
    r = frame_regs(frame, 0x1000 + 50);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win9;
    r->r9 = dlgproc;
    pe_win32_dispatch(50, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "fontless DialogBox yields WM_INITDIALOG");
    pe_gui_call(&wp9, ca9);
    uint64_t dlg5 = ca9[0];
    check(ca9[2] == dlg5,
          "no children: INITDIALOG wParam is the dialog");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_DIALOGBOX,
          "fontless dialog waits modally");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 32);
    r->rcx = dlg5;
    r->rdx = (uint64_t)(uintptr_t)rc9;
    check(pe_win32_dispatch(32, r) == 1 && rc9[0] == 0 &&
              rc9[1] == 0 && rc9[2] == 100 && rc9[3] == 100,
          "default units: 50du becomes 100px");
    /* 待ちの間に EndDialog したら、取り出しで終わる。 */
    r = frame_regs(frame, 0x1000 + 54);
    r->rcx = dlg5;
    r->rdx = 7;
    check(pe_win32_dispatch(54, r) == 1,
          "EndDialog during the wait accepted");
    take_res = 0;
    check(pe_gui_dialog_take(&take_res) == 1 && take_res == 7,
          "dialog_take completes with the EndDialog value");
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = dlg5;
    check(pe_win32_dispatch(13, r) == 0,
          "fontless dialog is gone");

    /* --- モードレス: CreateDialogParamA --- */
    build_dlg_tmpl(tmpl, 0);
    gsargs[5] = 0x55;
    r = frame_regs(frame, 0x1000 + 52); /* CreateDialogParamA */
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win9;
    r->r9 = dlgproc;
    pe_win32_dispatch(52, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "CreateDialog yields WM_INITDIALOG");
    pe_gui_call(&wp9, ca9);
    uint64_t mdlg = ca9[0];
    check(ca9[1] == 0x110 && ca9[3] == 0x55,
          "modeless WM_INITDIALOG with the init param");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == mdlg,
          "CreateDialog returns the hwnd");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = mdlg;
    check(pe_win32_dispatch(13, r) == 1,
          "modeless dialog stays alive");
    /* モードレスへの EndDialog は失敗する。 */
    r = frame_regs(frame, 0x1000 + 54);
    r->rcx = mdlg;
    r->rdx = 5;
    check(pe_win32_dispatch(54, r) == 0,
          "EndDialog on a modeless dialog fails");
    /* クリックは通常のキューへ入り、DispatchMessage が
     * DlgProc へ届ける。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 185;
    ev.y = 128;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3); /* GetMessageA */
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8500) == mdlg &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 1,
          "modeless click arrives via GetMessage");
    r = frame_regs(frame, 0x1000 + 6); /* DispatchMessageA */
    r->rcx = msgp;
    pe_win32_dispatch(6, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "DispatchMessage calls the DlgProc");
    pe_gui_call(&wp9, ca9);
    check(wp9 == dlgproc && ca9[0] == mdlg,
          "dispatch target is the DlgProc");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    pe_gui_clear_pending();
    destroy_app_window(frame, mdlg);
    r = frame_regs(frame, 0x1000 + 13);
    r->rcx = mdlg;
    check(pe_win32_dispatch(13, r) == 0,
          "modeless dialog destroyed");

    /* --- EDIT メッセージ (EM_*) --- */
    int64_t edml = create_child(frame, gsargs, win9, "EDIT",
                                NULL, 0x50000004, 10, 200, 200,
                                60, 301);
    int64_t edsl = create_child(frame, gsargs, win9, "EDIT",
                                NULL, 0x50000000, 10, 270, 200,
                                24, 302);
    check(edml != 0 && edsl != 0, "EM test edits created");
    memcpy(arena + 9400, "ab\r\ncd", 7);
    r = frame_regs(frame, 0x1000 + 15); /* SetWindowTextA */
    r->rcx = (uint64_t)edml;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    check(pe_win32_dispatch(15, r) == 1, "multiline text set");
    r = frame_regs(frame, 0x1000 + 18); /* SendMessageA */
    r->rcx = (uint64_t)edml;
    r->rdx = 0xBA; /* EM_GETLINECOUNT */
    check(pe_win32_dispatch(18, r) == 2,
          "EM_GETLINECOUNT is 2");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xBB; /* EM_LINEINDEX */
    r->r8 = 1;
    check(pe_win32_dispatch(18, r) == 4,
          "EM_LINEINDEX(1) is 4");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xBB;
    r->r8 = (uint64_t)-1;
    check(pe_win32_dispatch(18, r) == 4,
          "EM_LINEINDEX(-1) is the caret line");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xC1; /* EM_LINELENGTH */
    r->r8 = 0;
    check(pe_win32_dispatch(18, r) == 2,
          "EM_LINELENGTH(0) is 2");
    /* 選択 1..4 (複数行の改行は 2 文字として数える)。 */
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xB1; /* EM_SETSEL */
    r->r8 = 1;
    r->r9 = 4;
    pe_win32_dispatch(18, r);
    uint32_t *selp = (uint32_t *)(arena + 9750);
    selp[0] = selp[1] = 99;
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xB0; /* EM_GETSEL */
    r->r8 = (uint64_t)(uintptr_t)selp;
    r->r9 = (uint64_t)(uintptr_t)(selp + 1);
    check(pe_win32_dispatch(18, r) == 0x00040001 &&
              selp[0] == 1 && selp[1] == 4,
          "EM_GETSEL reports the selection");
    /* 選択 (改行 = 外部 2 文字) を "X" で置き換える
     * → "aXcd"、EN_CHANGE が親へ届く。 */
    memcpy(arena + 9400, "X", 2);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xC2; /* EM_REPLACESEL */
    r->r8 = 0;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9400);
    pe_win32_dispatch(18, r);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 16); /* GetWindowTextA */
    r->rcx = (uint64_t)edml;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 4 &&
              strcmp((char *)(arena + 9400), "aXcd") == 0,
          "EM_REPLACESEL replaced the selection");
    r = frame_regs(frame, 0x1000 + 3); /* GetMessageA */
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8500) == win9 &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 301 &&
              ((*(uint64_t *)(arena + 8516) >> 16) &
               0xFFFF) == 0x300,
          "EM_REPLACESEL sent EN_CHANGE");
    /* 上限: 3 にすると SetWindowText は 3 文字で
     * 切れる。 */
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xC5; /* EM_SETLIMITTEXT */
    r->r8 = 3;
    pe_win32_dispatch(18, r);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xD5; /* EM_GETLIMITTEXT */
    check(pe_win32_dispatch(18, r) == 3,
          "EM_GETLIMITTEXT is 3");
    memcpy(arena + 9400, "abcdef", 7);
    r = frame_regs(frame, 0x1000 + 15);
    r->rcx = (uint64_t)edml;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    pe_win32_dispatch(15, r);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edml;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 3 &&
              strcmp((char *)(arena + 9400), "abc") == 0,
          "limit clamps SetWindowText");
    /* 読み取り専用: 入力は効かないが選択はできる。 */
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xCF; /* EM_SETREADONLY */
    r->r8 = 1;
    check(pe_win32_dispatch(18, r) == 1, "EM_SETREADONLY ok");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 60;
    ev.y = 240;
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x51;
    ev.ch = 'q';
    pe_gui_push_input(&ev);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edml;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 3 &&
              strcmp((char *)(arena + 9400), "abc") == 0,
          "read-only edit ignores typing");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xB1; /* EM_SETSEL */
    r->r8 = 0;
    r->r9 = 1;
    pe_win32_dispatch(18, r);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xB0; /* EM_GETSEL */
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(18, r) == 0x00010000,
          "read-only edit still allows selection");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xCF;
    r->r8 = 0;
    pe_win32_dispatch(18, r);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x51;
    ev.ch = 'q';
    pe_gui_push_input(&ev);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edml;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 3 &&
              strcmp((char *)(arena + 9400), "qbc") == 0,
          "typing replaces the selection once writable");
    /* EM_SETSEL(-1) は選択を消す (キャレットは残る)。 */
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xB1;
    r->r8 = (uint64_t)-1;
    pe_win32_dispatch(18, r);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edml;
    r->rdx = 0xB0;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(18, r) == 0x00010001,
          "EM_SETSEL(-1) clears the selection");
    /* 1 行 EDIT: 行数は 1、全選択して置換できる。 */
    memcpy(arena + 9400, "hello", 6);
    r = frame_regs(frame, 0x1000 + 15);
    r->rcx = (uint64_t)edsl;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    pe_win32_dispatch(15, r);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edsl;
    r->rdx = 0xBA;
    check(pe_win32_dispatch(18, r) == 1,
          "single-line EM_GETLINECOUNT is 1");
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edsl;
    r->rdx = 0xB1;
    r->r8 = 0;
    r->r9 = (uint64_t)-1;
    pe_win32_dispatch(18, r);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edsl;
    r->rdx = 0xB0;
    r->r8 = 0;
    r->r9 = 0;
    check(pe_win32_dispatch(18, r) == 0x00050000,
          "EM_SETSEL end=-1 selects to the end");
    memcpy(arena + 9400, "bye", 4);
    r = frame_regs(frame, 0x1000 + 18);
    r->rcx = (uint64_t)edsl;
    r->rdx = 0xC2;
    r->r8 = 0;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9400);
    pe_win32_dispatch(18, r);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)edsl;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 3 &&
              strcmp((char *)(arena + 9400), "bye") == 0,
          "single-line replace-all works");
    destroy_app_window(frame, win9);

    /* ---- 段階 10: COMBOBOX とダイアログのキー処理 ---- */
    /* 前の節の通知が残っていたら PeekMessage で drain
     * する (取り出し専用なので待ちに入らない)。 */
    for (int i = 0; i < 40; i++) {
        gsargs[5] = 1; /* PM_REMOVE */
        r = frame_regs(frame, 0x1000 + 4); /* PeekMessageA */
        r->rcx = msgp;
        if (pe_win32_dispatch(4, r) != 1) {
            break;
        }
    }
    pe_gui_clear_pending();
    uint64_t win10 = create_app_window(frame, gsargs, 40, 30,
                                       480, 340);
    check(win10 != 0, "stage10 window created");
    /* 子は作成順が Tab 順になるよう並べる: コンボ 601、
     * Tab 対象外の EDIT 603、EDIT 604、ボタン 605、
     * SIMPLE コンボ 602。 */
    int64_t cbA = create_child(frame, gsargs, win10, "COMBOBOX",
                               NULL, 0x50010002, 10, 10, 200,
                               120, 601);
    int64_t edSkip = create_child(frame, gsargs, win10, "EDIT",
                                  NULL, 0x50000000, 10, 140,
                                  200, 24, 603);
    int64_t edT = create_child(frame, gsargs, win10, "EDIT",
                               NULL, 0x50010000, 10, 170, 200,
                               24, 604);
    int64_t btnT = create_child(frame, gsargs, win10, "BUTTON",
                                "B", 0x50010000, 10, 200, 80,
                                26, 605);
    int64_t cbS = create_child(frame, gsargs, win10, "COMBOBOX",
                               NULL, 0x50010001, 220, 10, 200,
                               100, 602);
    check(cbA != 0 && edSkip != 0 && edT != 0 && btnT != 0 &&
              cbS != 0,
          "stage10 children created");
    /* --- Tab 移動 (GetFocus で確認) --- */
    r = frame_regs(frame, 0x1000 + 55); /* SetFocus */
    r->rcx = (uint64_t)cbA;
    pe_win32_dispatch(55, r);
    r = frame_regs(frame, 0x1000 + 56); /* GetFocus */
    check(pe_win32_dispatch(56, r) == cbA,
          "focus starts on the combo");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x09;
    ev.ch = '\t';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 56);
    check(pe_win32_dispatch(56, r) == edT,
          "Tab skips the non-tabstop EDIT");
    /* Tab で移った先へ打鍵が届く。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x4B;
    ev.ch = 'k';
    pe_gui_push_input(&ev);
    memset(arena + 9400, 0, 16);
    r = frame_regs(frame, 0x1000 + 16); /* GetWindowTextA */
    r->rcx = (uint64_t)edT;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9400);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 1 &&
              strcmp((char *)(arena + 9400), "k") == 0,
          "typing lands in the tabbed-to EDIT");
    r = frame_regs(frame, 0x1000 + 3); /* GetMessageA */
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              (*(uint64_t *)(arena + 8516) & 0xFFFF) == 604 &&
              ((*(uint64_t *)(arena + 8516) >> 16) &
               0xFFFF) == 0x300,
          "EN_CHANGE from the tabbed-to EDIT");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x09;
    ev.ch = '\t';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 56);
    check(pe_win32_dispatch(56, r) == btnT,
          "Tab moves to the button");
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 56);
    check(pe_win32_dispatch(56, r) == cbS,
          "Tab moves to the SIMPLE combo");
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 56);
    check(pe_win32_dispatch(56, r) == cbA,
          "Tab wraps to the first stop");
    ev.shift = 1;
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 56);
    check(pe_win32_dispatch(56, r) == cbS,
          "Shift+Tab wraps backwards");
    /* --- CB_* メッセージの往復 --- */
    check(send_msg(frame, (uint64_t)cbA, 0x143, 0,
                   str_at(9400, "beta")) == 0,
          "CB_ADDSTRING returns 0");
    check(send_msg(frame, (uint64_t)cbA, 0x143, 0,
                   str_at(9400, "alpha")) == 1,
          "CB_ADDSTRING returns 1");
    check(send_msg(frame, (uint64_t)cbA, 0x146, 0, 0) == 2,
          "CB_GETCOUNT is 2");
    check(send_msg(frame, (uint64_t)cbA, 0x14A, 1,
                   str_at(9400, "mid")) == 1,
          "CB_INSERTSTRING inserts at 1");
    check(send_msg(frame, (uint64_t)cbA, 0x146, 0, 0) == 3,
          "CB_GETCOUNT is 3 after insert");
    memset(arena + 9450, 0, 16);
    check(send_msg(frame, (uint64_t)cbA, 0x148, 1,
                   (uint64_t)(uintptr_t)(arena + 9450)) == 3 &&
              strcmp((char *)(arena + 9450), "mid") == 0,
          "CB_GETLBTEXT reads the item");
    check(send_msg(frame, (uint64_t)cbA, 0x149, 0, 0) == 4,
          "CB_GETLBTEXTLEN of beta");
    check(send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) == -1,
          "CB_GETCURSEL is CB_ERR with no selection");
    check(send_msg(frame, (uint64_t)cbA, 0x14E, 2, 0) == 2,
          "CB_SETCURSEL accepts 2");
    check(send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) == 2,
          "CB_GETCURSEL is 2");
    memset(arena + 9450, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)cbA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9450);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 5 &&
              strcmp((char *)(arena + 9450), "alpha") == 0,
          "selection syncs the combo text");
    check(send_msg(frame, (uint64_t)cbA, 0x144, 0, 0) == 2,
          "CB_DELETESTRING returns the new count");
    check(send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) == 1,
          "selection shifts after delete");
    check(send_msg(frame, (uint64_t)cbA, 0x14E, 99, 0) == -1,
          "CB_SETCURSEL out of range is CB_ERR");
    check(send_msg(frame, (uint64_t)cbA, 0x148, 99,
                   (uint64_t)(uintptr_t)(arena + 9450)) == -1,
          "CB_GETLBTEXT out of range is CB_ERR");
    check(send_msg(frame, (uint64_t)edT, 0x143, 0,
                   str_at(9400, "no")) == -1,
          "CB_ADDSTRING to an EDIT is CB_ERR");
    check(send_msg(frame, (uint64_t)cbA, 0x14B, 0, 0) == 0,
          "CB_RESETCONTENT ok");
    check(send_msg(frame, (uint64_t)cbA, 0x146, 0, 0) == 0 &&
              send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) ==
                  -1,
          "reset clears items and selection");
    send_msg(frame, (uint64_t)cbA, 0x143, 0,
             str_at(9400, "alpha"));
    send_msg(frame, (uint64_t)cbA, 0x143, 0,
             str_at(9400, "beta"));
    send_msg(frame, (uint64_t)cbA, 0x143, 0,
             str_at(9400, "gamma"));
    /* --- ドロップ状態と通知 (メッセージ経由) --- */
    check(send_msg(frame, (uint64_t)cbA, 0x157, 0, 0) == 0,
          "not dropped at first");
    check(send_msg(frame, (uint64_t)cbA, 0x14F, 1, 0) == 1,
          "CB_SHOWDROPDOWN opens");
    check(send_msg(frame, (uint64_t)cbA, 0x157, 0, 0) == 1,
          "CB_GETDROPPEDSTATE is 1");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)(arena + 8508) == 0x111 &&
              *(uint64_t *)(arena + 8516) ==
                  ((7ULL << 16) | 601),
          "CBN_DROPDOWN notified");
    check(send_msg(frame, (uint64_t)cbA, 0x14F, 0, 0) == 1,
          "CB_SHOWDROPDOWN closes");
    check(send_msg(frame, (uint64_t)cbA, 0x157, 0, 0) == 0,
          "closed again");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((8ULL << 16) | 601),
          "CBN_CLOSEUP notified");
    /* --- ドロップ一覧のクリックで選択 --- */
    send_msg(frame, (uint64_t)cbA, 0x14F, 1, 0);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    pe_win32_dispatch(3, r); /* CBN_DROPDOWN を読み捨てる */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 150;
    ev.y = 114; /* 一覧 3 行目 (gamma) */
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    check(send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) == 2,
          "click in the dropped list selects gamma");
    check(send_msg(frame, (uint64_t)cbA, 0x157, 0, 0) == 0,
          "list closed after the click");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((1ULL << 16) | 601),
          "CBN_SELCHANGE notified first");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((9ULL << 16) | 601),
          "CBN_SELENDOK follows");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((8ULL << 16) | 601),
          "CBN_CLOSEUP follows");
    memset(arena + 9450, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)cbA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9450);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 5 &&
              strcmp((char *)(arena + 9450), "gamma") == 0,
          "text is gamma after the click");
    /* --- Esc で取り消し --- */
    send_msg(frame, (uint64_t)cbA, 0x14F, 1, 0);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    pe_win32_dispatch(3, r);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x1B;
    pe_gui_push_input(&ev);
    check(send_msg(frame, (uint64_t)cbA, 0x157, 0, 0) == 0 &&
              send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) ==
                  2,
          "Esc closes without changing the selection");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((10ULL << 16) | 601),
          "CBN_SELENDCANCEL notified");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((8ULL << 16) | 601),
          "CBN_CLOSEUP after cancel");
    /* --- 編集部への打鍵と編集選択 --- */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 60;
    ev.y = 50; /* 編集部の文字側 */
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x58;
    ev.ch = 'x';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((5ULL << 16) | 601),
          "CBN_EDITCHANGE notified");
    memset(arena + 9450, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)cbA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9450);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 6 &&
              strcmp((char *)(arena + 9450), "gammax") == 0,
          "typing appends in the edit part");
    check(send_msg(frame, (uint64_t)cbA, 0x147, 0, 0) == 2,
          "typing does not change the selection");
    check(send_msg(frame, (uint64_t)cbA, 0x142, 0,
                   2 | (4ULL << 16)) == 1,
          "CB_SETEDITSEL accepts");
    uint32_t *eselp = (uint32_t *)(arena + 9760);
    eselp[0] = eselp[1] = 99;
    check(send_msg(frame, (uint64_t)cbA, 0x140,
                   (uint64_t)(uintptr_t)eselp,
                   (uint64_t)(uintptr_t)(eselp + 1)) ==
                  (int64_t)((4ULL << 16) | 2) &&
              eselp[0] == 2 && eselp[1] == 4,
          "CB_GETEDITSEL reports the edit selection");
    check(send_msg(frame, (uint64_t)cbA, 0x141, 3, 0) == 1,
          "CB_LIMITTEXT accepts");
    r = frame_regs(frame, 0x1000 + 15); /* SetWindowTextA */
    r->rcx = (uint64_t)cbA;
    r->rdx = str_at(9400, "abcdef");
    pe_win32_dispatch(15, r);
    memset(arena + 9450, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)cbA;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9450);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 3 &&
              strcmp((char *)(arena + 9450), "abc") == 0,
          "CB_LIMITTEXT clamps SetWindowText");
    /* --- SIMPLE の常時一覧クリック --- */
    send_msg(frame, (uint64_t)cbS, 0x143, 0,
             str_at(9400, "one"));
    send_msg(frame, (uint64_t)cbS, 0x143, 0,
             str_at(9400, "two"));
    send_msg(frame, (uint64_t)cbS, 0x143, 0,
             str_at(9400, "three"));
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 300;
    ev.y = 95; /* SIMPLE の 2 行目 (two) */
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    check(send_msg(frame, (uint64_t)cbS, 0x147, 0, 0) == 1,
          "SIMPLE list click selects two");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint64_t *)(arena + 8516) ==
                  ((1ULL << 16) | 602),
          "SIMPLE click notifies CBN_SELCHANGE");
    /* --- CBS_SORT と作れないコンボ --- */
    int64_t cbSort = create_child(frame, gsargs, win10,
                                  "COMBOBOX", NULL, 0x50000102,
                                  220, 130, 200, 120, 606);
    check(cbSort != 0, "sorted combo created");
    check(send_msg(frame, (uint64_t)cbSort, 0x143, 0,
                   str_at(9400, "pear")) == 0,
          "sort: pear first");
    check(send_msg(frame, (uint64_t)cbSort, 0x143, 0,
                   str_at(9400, "Apple")) == 0,
          "sort: Apple jumps to the top");
    check(send_msg(frame, (uint64_t)cbSort, 0x143, 0,
                   str_at(9400, "banana")) == 1,
          "sort: banana in the middle");
    memset(arena + 9450, 0, 16);
    check(send_msg(frame, (uint64_t)cbSort, 0x148, 2,
                   (uint64_t)(uintptr_t)(arena + 9450)) == 4 &&
              strcmp((char *)(arena + 9450), "pear") == 0,
          "sort order is Apple, banana, pear");
    check(create_child(frame, gsargs, win10, "COMBOBOX", NULL,
                       0x50000012, 220, 260, 100, 60, 608) ==
              0,
          "owner-draw combo creation fails");
    check(create_child(frame, gsargs, win10, "COMBOBOX", NULL,
                       0x50000000, 220, 260, 100, 60, 608) ==
              0,
          "combo with no type bits fails");
    /* --- 定義アトム 0x85 と DROPDOWNLIST の文字列 --- */
    gsargs[5] = 220;
    gsargs[6] = 260;
    gsargs[7] = 200;
    gsargs[8] = 100;
    gsargs[9] = win10;
    gsargs[10] = 607;
    gsargs[11] = 0;
    gsargs[12] = 0;
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = 0;
    r->rdx = 0x85;
    r->r8 = 0;
    r->r9 = 0x50000003; /* CBS_DROPDOWNLIST */
    int64_t cbAtom = pe_win32_dispatch(1, r);
    check(cbAtom != 0, "atom 0x85 creates a combo");
    send_msg(frame, (uint64_t)cbAtom, 0x143, 0,
             str_at(9400, "red"));
    send_msg(frame, (uint64_t)cbAtom, 0x143, 0,
             str_at(9400, "blue"));
    r = frame_regs(frame, 0x1000 + 15);
    r->rcx = (uint64_t)cbAtom;
    r->rdx = str_at(9400, "blue");
    pe_win32_dispatch(15, r);
    check(send_msg(frame, (uint64_t)cbAtom, 0x147, 0, 0) == 1,
          "DROPDOWNLIST SetWindowText selects the match");
    r = frame_regs(frame, 0x1000 + 15);
    r->rcx = (uint64_t)cbAtom;
    r->rdx = str_at(9400, "green");
    pe_win32_dispatch(15, r);
    check(send_msg(frame, (uint64_t)cbAtom, 0x147, 0, 0) == 1,
          "unmatched SetWindowText keeps the selection");
    memset(arena + 9450, 0, 16);
    r = frame_regs(frame, 0x1000 + 16);
    r->rcx = (uint64_t)cbAtom;
    r->rdx = (uint64_t)(uintptr_t)(arena + 9450);
    r->r8 = 32;
    check(pe_win32_dispatch(16, r) == 4 &&
              strcmp((char *)(arena + 9450), "blue") == 0,
          "unmatched SetWindowText keeps the text");

    /* --- テンプレートの ComboBox 項目 (kind 4) --- */
    build_dlg_tmpl(tmpl, 4);
    gsargs[5] = 0;
    r = frame_regs(frame, 0x1000 + 50);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win10;
    r->r9 = dlgproc;
    pe_win32_dispatch(50, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "ComboBox template now opens");
    pe_gui_call(&wp9, ca9);
    uint64_t dlg4 = ca9[0];
    r = frame_regs(frame, 0x1000 + 39); /* GetDlgItem */
    r->rcx = dlg4;
    r->rdx = 100;
    int64_t cb4 = pe_win32_dispatch(39, r);
    check(cb4 != 0, "template ComboBox item exists");
    check(send_msg(frame, (uint64_t)cb4, 0x143, 0,
                   str_at(9400, "x")) == 0,
          "template combo accepts CB_ADDSTRING");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 54); /* EndDialog */
    r->rcx = dlg4;
    r->rdx = 5;
    check(pe_win32_dispatch(54, r) == 1, "EndDialog (kind 4)");
    take_res = 0;
    check(pe_gui_dialog_take(&take_res) == 1 && take_res == 5,
          "kind 4 dialog completes");

    /* --- ダイアログのキー処理 (kind 6) --- */
    build_dlg_tmpl(tmpl, 6);
    gsargs[5] = 0;
    r = frame_regs(frame, 0x1000 + 50);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win10;
    r->r9 = dlgproc;
    pe_win32_dispatch(50, r);
    check(pe_gui_pending() == PE_GUI_Y_CALL,
          "kind 6 dialog yields WM_INITDIALOG");
    pe_gui_call(&wp9, ca9);
    uint64_t dlg6 = ca9[0];
    r = frame_regs(frame, 0x1000 + 39);
    r->rcx = dlg6;
    r->rdx = 502;
    int64_t cb6 = pe_win32_dispatch(39, r);
    r = frame_regs(frame, 0x1000 + 39);
    r->rcx = dlg6;
    r->rdx = 501;
    int64_t ed6 = pe_win32_dispatch(39, r);
    r = frame_regs(frame, 0x1000 + 39);
    r->rcx = dlg6;
    r->rdx = 1;
    int64_t ok6 = pe_win32_dispatch(39, r);
    check(cb6 != 0 && ed6 != 0 && ok6 != 0,
          "kind 6 items found");
    send_msg(frame, (uint64_t)cb6, 0x143, 0,
             str_at(9400, "one"));
    send_msg(frame, (uint64_t)cb6, 0x143, 0,
             str_at(9400, "two"));
    send_msg(frame, (uint64_t)cb6, 0x143, 0,
             str_at(9400, "three"));
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_DIALOGBOX,
          "kind 6 dialog waits modally");
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 56); /* GetFocus */
    check(pe_win32_dispatch(56, r) == ed6,
          "dialog focus starts on the EDIT");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x09;
    ev.ch = '\t';
    pe_gui_push_input(&ev);
    r = frame_regs(frame, 0x1000 + 56);
    check(pe_win32_dispatch(56, r) == cb6,
          "Tab moves to the dialog combo");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x28; /* Down */
    pe_gui_push_input(&ev);
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "Down in the dialog combo queues a delivery");
    pe_gui_call(&wp9, ca9);
    check(ca9[1] == 0x111 && (ca9[2] & 0xFFFF) == 502 &&
              ((ca9[2] >> 16) & 0xFFFF) == 1,
          "CBN_SELCHANGE delivered to the DlgProc");
    check(send_msg(frame, (uint64_t)cb6, 0x147, 0, 0) == 0,
          "dialog combo selection is one");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    pe_gui_clear_pending();
    /* Enter: フォーカスはコンボなので既定ボタン IDOK。 */
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x0D;
    ev.ch = '\r';
    pe_gui_push_input(&ev);
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "Enter queues the default button");
    pe_gui_call(&wp9, ca9);
    check(ca9[1] == 0x111 && (ca9[2] & 0xFFFF) == 1 &&
              ((ca9[2] >> 16) & 0xFFFF) == 0 &&
              ca9[3] == (uint64_t)ok6,
          "default button is the BS_DEFPUSHBUTTON child");
    r = frame_regs(frame, 0x1000 + 54);
    r->rcx = dlg6;
    r->rdx = 9;
    check(pe_win32_dispatch(54, r) == 1, "EndDialog(9)");
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 9,
          "DialogBox returns 9 after Enter");
    pe_gui_clear_pending();
    /* --- DM_SETDEFID で既定を付け替える --- */
    build_dlg_tmpl(tmpl, 6);
    gsargs[5] = 0;
    r = frame_regs(frame, 0x1000 + 50);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win10;
    r->r9 = dlgproc;
    pe_win32_dispatch(50, r);
    pe_gui_call(&wp9, ca9);
    uint64_t dlg6b = ca9[0];
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    pe_gui_clear_pending();
    check(send_msg(frame, dlg6b, 0x400, 0, 0) == 0,
          "DM_GETDEFID is 0 before setting");
    check(send_msg(frame, dlg6b, 0x401, 2, 0) == 1,
          "DM_SETDEFID accepts");
    check(send_msg(frame, dlg6b, 0x400, 0, 0) ==
              (int64_t)((0x534BULL << 16) | 2),
          "DM_GETDEFID reads back with the DC_HASDEFID flag");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x0D;
    ev.ch = '\r';
    pe_gui_push_input(&ev);
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "Enter follows DM_SETDEFID");
    pe_gui_call(&wp9, ca9);
    check(ca9[1] == 0x111 && (ca9[2] & 0xFFFF) == 2,
          "Enter now activates the IDCANCEL button");
    r = frame_regs(frame, 0x1000 + 54);
    r->rcx = dlg6b;
    r->rdx = 3;
    pe_win32_dispatch(54, r);
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 3,
          "DialogBox returns 3 after the defid Enter");
    pe_gui_clear_pending();
    /* --- Esc と DefDlgProcA --- */
    build_dlg_tmpl(tmpl, 6);
    gsargs[5] = 0;
    r = frame_regs(frame, 0x1000 + 50);
    r->rcx = 0;
    r->rdx = (uint64_t)(uintptr_t)tmpl;
    r->r8 = win10;
    r->r9 = dlgproc;
    pe_win32_dispatch(50, r);
    pe_gui_call(&wp9, ca9);
    uint64_t dlg6c = ca9[0];
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    pe_gui_clear_pending();
    r = frame_regs(frame, 0x1000 + 57); /* DefDlgProcA */
    r->rcx = dlg6c;
    r->rdx = 0x110; /* WM_INITDIALOG */
    check(pe_win32_dispatch(57, r) == 1,
          "DefDlgProcA returns TRUE for WM_INITDIALOG");
    r = frame_regs(frame, 0x1000 + 57);
    r->rcx = dlg6c;
    r->rdx = 0x111; /* WM_COMMAND */
    r->r8 = 1;
    check(pe_win32_dispatch(57, r) == 0,
          "DefDlgProcA does not close on WM_COMMAND");
    r = frame_regs(frame, 0x1000 + 57);
    r->rcx = win10;
    r->rdx = 0x110;
    check(pe_win32_dispatch(57, r) == 0,
          "DefDlgProcA on a plain window is 0");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x1B; /* Esc */
    pe_gui_push_input(&ev);
    check(pe_gui_dialog_take(&take_res) == 0 &&
              pe_gui_pending() == PE_GUI_Y_CALL_AGAIN,
          "Esc queues IDCANCEL");
    pe_gui_call(&wp9, ca9);
    check(ca9[1] == 0x111 && ca9[2] == 2 && ca9[3] == 0,
          "Esc delivers WM_COMMAND IDCANCEL with lParam 0");
    r = frame_regs(frame, 0x1000 + 54);
    r->rcx = dlg6c;
    r->rdx = 2;
    pe_win32_dispatch(54, r);
    cr9 = frame_regs(frame, 30);
    cr9->r10 = 1;
    pe_wndproc_returned(cr9);
    check(pe_gui_pending() == PE_GUI_Y_RET &&
              pe_gui_final_result() == 2,
          "DialogBox returns 2 after Esc");
    pe_gui_clear_pending();
    /* ===== 段階 11: EDIT の仕上げ ===== */
    uint64_t win11 = create_app_window(frame, gsargs, 320, 240,
                                       300, 200);
    check(win11 != 0, "stage11 window created");
    int64_t ed11 = create_child(frame, gsargs, win11, "EDIT", "",
                                0x50000000u, 10, 10, 200, 24,
                                601);
    check(ed11 != 0, "stage11 EDIT created");
    int64_t ed11m = create_child(frame, gsargs, win11, "EDIT", "",
                                 0x50000004u, /* ES_MULTILINE */
                                 10, 50, 200, 60, 602);
    check(ed11m != 0, "stage11 multiline EDIT created");
    uint32_t *sel11 = (uint32_t *)(arena + 9800);
    /* WM_SETTEXT は変更フラグを立てず、取り消し
     * スナップショットは取る。 */
    check(send_msg(frame, (uint64_t)ed11, 0x000C, 0,
                   str_at(9400, "hello")) == 1,
          "stage11 WM_SETTEXT");
    check(send_msg(frame, (uint64_t)ed11, 0x00B8, 0, 0) == 0,
          "WM_SETTEXT does not set the modify flag");
    check(send_msg(frame, (uint64_t)ed11, 0x00C6, 0, 0) == 1,
          "WM_SETTEXT takes an undo snapshot");
    /* REPLACESEL は変更フラグを立てる。 */
    send_msg(frame, (uint64_t)ed11, 0x00B1, 1, 3);
    check(send_msg(frame, (uint64_t)ed11, 0x00C2, 0,
                   str_at(9400, "X")) == 0,
          "EM_REPLACESEL ok");
    memset(arena + 9500, 0, 16);
    check(send_msg(frame, (uint64_t)ed11, 0x000D, 32,
                   (uint64_t)(uintptr_t)(arena + 9500)) == 4 &&
              strcmp((char *)(arena + 9500), "hXlo") == 0,
          "REPLACESEL replaced the selection");
    check(send_msg(frame, (uint64_t)ed11, 0x00B8, 0, 0) == 1,
          "REPLACESEL sets the modify flag");
    /* EM_UNDO: 交換の意味論 (2 回目はやり直し相当)。 */
    check(send_msg(frame, (uint64_t)ed11, 0x00C7, 0, 0) == 1,
          "EM_UNDO ok");
    memset(arena + 9500, 0, 16);
    check(send_msg(frame, (uint64_t)ed11, 0x000D, 32,
                   (uint64_t)(uintptr_t)(arena + 9500)) == 5 &&
              strcmp((char *)(arena + 9500), "hello") == 0,
          "EM_UNDO restores the text");
    check(send_msg(frame, (uint64_t)ed11, 0x00B8, 0, 0) == 1,
          "EM_UNDO sets the modify flag");
    check(send_msg(frame, (uint64_t)ed11, 0x00C7, 0, 0) == 1,
          "second EM_UNDO ok");
    memset(arena + 9500, 0, 16);
    check(send_msg(frame, (uint64_t)ed11, 0x000D, 32,
                   (uint64_t)(uintptr_t)(arena + 9500)) == 4 &&
              strcmp((char *)(arena + 9500), "hXlo") == 0,
          "second EM_UNDO redoes (single-level swap)");
    send_msg(frame, (uint64_t)ed11, 0x00B9, 0, 0);
    check(send_msg(frame, (uint64_t)ed11, 0x00B8, 0, 0) == 0,
          "EM_SETMODIFY clears the flag");
    /* EM_GETLINE: 終端を付けず、範囲外の行は 0。 */
    *(uint16_t *)(arena + 9900) = 64;
    memset(arena + 9902, 0xAA, 16);
    check(send_msg(frame, (uint64_t)ed11, 0x00C4, 0,
                   (uint64_t)(uintptr_t)(arena + 9900)) == 4 &&
              memcmp(arena + 9902, "hXlo", 4) == 0 &&
              arena[9906] == 0xAA,
          "EM_GETLINE copies the line without a NUL");
    check(send_msg(frame, (uint64_t)ed11, 0x00C4, 1,
                   (uint64_t)(uintptr_t)(arena + 9900)) == 0,
          "EM_GETLINE out of range returns 0");
    /* パスワード文字: 描画だけ伏せ字になり、本文は
     * そのまま返る。描画は 1 文字ずつ行われるので、
     * 1 文字の本文で last_text を比べる。 */
    send_msg(frame, (uint64_t)ed11, 0x000C, 0,
             str_at(9400, "Q"));
    strcpy(last_text, "?");
    send_msg(frame, (uint64_t)ed11, 0x00CC, '*', 0);
    check(send_msg(frame, (uint64_t)ed11, 0x00D2, 0, 0) == '*',
          "EM_GETPASSWORDCHAR reports the char");
    check(strcmp(last_text, "*") == 0,
          "password char masks the painted text");
    memset(arena + 9500, 0, 16);
    check(send_msg(frame, (uint64_t)ed11, 0x000D, 32,
                   (uint64_t)(uintptr_t)(arena + 9500)) == 1 &&
              strcmp((char *)(arena + 9500), "Q") == 0,
          "GetWindowText still returns the real text");
    send_msg(frame, (uint64_t)ed11, 0x00CC, 0, 0);
    check(send_msg(frame, (uint64_t)ed11, 0x00D2, 0, 0) == 0 &&
              strcmp(last_text, "Q") == 0,
          "password char 0 restores plain painting");
    /* 複数行の EM_GETLINE。 */
    check(send_msg(frame, (uint64_t)ed11m, 0x000C, 0,
                   str_at(9400, "ab\r\ncd")) == 1,
          "stage11 multiline WM_SETTEXT");
    check(send_msg(frame, (uint64_t)ed11m, 0x00BA, 0, 0) == 2,
          "multiline has two lines");
    check(send_msg(frame, (uint64_t)ed11m, 0x00B8, 0, 0) == 0,
          "multiline WM_SETTEXT leaves modify clear");
    *(uint16_t *)(arena + 9900) = 64;
    memset(arena + 9902, 0xAA, 16);
    check(send_msg(frame, (uint64_t)ed11m, 0x00C4, 0,
                   (uint64_t)(uintptr_t)(arena + 9900)) == 2 &&
              memcmp(arena + 9902, "ab", 2) == 0,
          "EM_GETLINE line 0");
    *(uint16_t *)(arena + 9900) = 64;
    memset(arena + 9902, 0xAA, 16);
    check(send_msg(frame, (uint64_t)ed11m, 0x00C4, 1,
                   (uint64_t)(uintptr_t)(arena + 9900)) == 2 &&
              memcmp(arena + 9902, "cd", 2) == 0,
          "EM_GETLINE line 1");
    check(send_msg(frame, (uint64_t)ed11m, 0x00C4, 2,
                   (uint64_t)(uintptr_t)(arena + 9900)) == 0,
          "EM_GETLINE line 2 out of range");
    *(uint16_t *)(arena + 9900) = 1;
    memset(arena + 9902, 0xAA, 16);
    check(send_msg(frame, (uint64_t)ed11m, 0x00C4, 0,
                   (uint64_t)(uintptr_t)(arena + 9900)) == 1 &&
              arena[9902] == 'a' && arena[9903] == 0xAA,
          "EM_GETLINE honours the buffer size word");
    /* Shift 付き移動の選択拡張と、入力での置き換え。 */
    send_msg(frame, (uint64_t)ed11, 0x000C, 0,
             str_at(9400, "abcd"));
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_MOUSE;
    ev.x = 400;
    ev.y = 262; /* ed11 の中 */
    ev.buttons = 1;
    pe_gui_push_input(&ev);
    ev.buttons = 0;
    pe_gui_push_input(&ev);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x25; /* Left */
    ev.shift = 1;
    pe_gui_push_input(&ev);
    sel11[0] = sel11[1] = 99;
    send_msg(frame, (uint64_t)ed11, 0x00B0,
             (uint64_t)(uintptr_t)sel11,
             (uint64_t)(uintptr_t)(sel11 + 1));
    check(sel11[0] == 3 && sel11[1] == 4,
          "Shift+Left extends the selection");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x27; /* Right */
    ev.shift = 1;
    pe_gui_push_input(&ev);
    sel11[0] = sel11[1] = 99;
    send_msg(frame, (uint64_t)ed11, 0x00B0,
             (uint64_t)(uintptr_t)sel11,
             (uint64_t)(uintptr_t)(sel11 + 1));
    check(sel11[0] == 4 && sel11[1] == 4,
          "Shift+Right shrinks back to the anchor");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x24; /* Home */
    ev.shift = 1;
    pe_gui_push_input(&ev);
    sel11[0] = sel11[1] = 99;
    send_msg(frame, (uint64_t)ed11, 0x00B0,
             (uint64_t)(uintptr_t)sel11,
             (uint64_t)(uintptr_t)(sel11 + 1));
    check(sel11[0] == 0 && sel11[1] == 4,
          "Shift+Home extends to the line start");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x5A;
    ev.ch = 'z';
    pe_gui_push_input(&ev);
    memset(arena + 9500, 0, 16);
    check(send_msg(frame, (uint64_t)ed11, 0x000D, 32,
                   (uint64_t)(uintptr_t)(arena + 9500)) == 1 &&
              strcmp((char *)(arena + 9500), "z") == 0,
          "typing replaces the extended selection");
    sel11[0] = sel11[1] = 99;
    send_msg(frame, (uint64_t)ed11, 0x00B0,
             (uint64_t)(uintptr_t)sel11,
             (uint64_t)(uintptr_t)(sel11 + 1));
    check(sel11[0] == 1 && sel11[1] == 1,
          "caret after replacement");
    /* Shift 無しの Left は選択を左端へ畳む。Home /
     * End はキャレット移動。 */
    send_msg(frame, (uint64_t)ed11, 0x00B1, 0, 1);
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x25;
    pe_gui_push_input(&ev);
    sel11[0] = sel11[1] = 99;
    send_msg(frame, (uint64_t)ed11, 0x00B0,
             (uint64_t)(uintptr_t)sel11,
             (uint64_t)(uintptr_t)(sel11 + 1));
    check(sel11[0] == 0 && sel11[1] == 0,
          "plain Left collapses to the left edge");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x23; /* End */
    pe_gui_push_input(&ev);
    sel11[0] = sel11[1] = 99;
    send_msg(frame, (uint64_t)ed11, 0x00B0,
             (uint64_t)(uintptr_t)sel11,
             (uint64_t)(uintptr_t)(sel11 + 1));
    check(sel11[0] == 1 && sel11[1] == 1,
          "End moves the caret to the end");
    destroy_app_window(frame, win11);
    destroy_app_window(frame, win10);

    pe_clear_context();
    /* ===== 段階 11: 共通ファイルダイアログ =====
     * COMDLG32 だけの文脈で、ホスト側からマウスと
     * キーを入れて pe_gui_filedlg_take で結果を読む。
     * ルートの一覧は Hello.app (フォルダ) の後に
     * *.txt の組み込みファイルが並ぶ。 */
    pe_info ginfo11;
    memset(&ginfo11, 0, sizeof(ginfo11));
    ginfo11.image_base = 0x140000000ULL;
    static const char *const CNAMES11[] = {
        "GetOpenFileNameA", "GetSaveFileNameA",
        "CommDlgExtendedError",
    };
    for (int i = 0; i < 3; i++) {
        memcpy(ginfo11.imports[i].dll, "COMDLG32.dll", 13);
        memcpy(ginfo11.imports[i].func, CNAMES11[i],
               strlen(CNAMES11[i]) + 1);
    }
    ginfo11.import_count = 3;
    for (int i = 0; i < 3; i++) {
        check(pe_import_supported(&ginfo11.imports[i]),
              "stage 11 COMDLG32 import recognised");
    }
    pe_set_context(&ginfo11, &gpio9, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    fill_hist_n = 0;
    /* フィルタ文字列 (arena+23000): "Text" NUL "*.txt"
     * NUL NUL。OFN 本体は arena+21000、ファイル
     * バッファは arena+22000。複数選択の検証は、
     * vfs_write で作る専用フォルダ t11 の中身
     * (a.txt / b.txt / c.txt) で決定的に行う。 */
    check(vfs_write("t11/a.txt", "A", 1) == 0 &&
              vfs_write("t11/b.txt", "B", 1) == 0 &&
              vfs_write("t11/c.txt", "C", 1) == 0,
          "stage11 test files created");
    uint8_t *flt11 = arena + 23000;
    memcpy(flt11, "Text", 5);
    memcpy(flt11 + 5, "*.txt", 6);
    flt11[11] = '\0';
    uint8_t *ofn11 = arena + 21000;
    uint8_t *fbuf11 = arena + 22000;
    /* OFN を組む: file_init は lpstrFile の初期内容、
     * cap は nMaxFile、idir は lpstrInitialDir
     * (NULL なら 0)。 */
#define FD_SETUP11(file_init, cap, flags, idir)                        \
    do {                                                               \
        memset(ofn11, 0, 200);                                         \
        memset(fbuf11, 0, 512);                                        \
        memcpy(fbuf11, (file_init), strlen(file_init) + 1);            \
        *(uint32_t *)(ofn11 + 0) = 160;                                \
        *(uint64_t *)(ofn11 + 24) =                                    \
            (uint64_t)(uintptr_t)flt11;                                \
        *(uint32_t *)(ofn11 + 44) = 1;                                 \
        *(uint64_t *)(ofn11 + 48) =                                    \
            (uint64_t)(uintptr_t)fbuf11;                               \
        *(uint32_t *)(ofn11 + 56) = (cap);                             \
        *(uint64_t *)(ofn11 + 80) =                                    \
            (uint64_t)(uintptr_t)(idir);                               \
        *(uint32_t *)(ofn11 + 96) = (flags);                           \
    } while (0)
    char tbuf11[1056];
    uint64_t tfp = 0, top11 = 0, tres = 0;
    uint32_t tlen = 0, toe = 0;
    /* ダイアログ箱は (100,75)、一覧は x=112, y=139、
     * 行高 20。t11 の中は行 0 = ".."、行 1 = a.txt、
     * 行 2 = b.txt、行 3 = c.txt。OK ボタンは
     * (344..432, 373..399)。 */
#define FD_CLICK11(cx, cy)                                             \
    do {                                                               \
        memset(&ev, 0, sizeof(ev));                                    \
        ev.kind = PE_IN_MOUSE;                                         \
        ev.x = (cx);                                                   \
        ev.y = (cy);                                                   \
        ev.buttons = 1;                                                \
        pe_gui_push_input(&ev);                                        \
        ev.buttons = 0;                                                \
        pe_gui_push_input(&ev);                                        \
    } while (0)
#define FD_TAKE11()                                                    \
    pe_gui_filedlg_take(&tfp, tbuf11, sizeof(tbuf11), &tlen,           \
                        &top11, &toe, &tres)
    /* --- 複数選択: 2 ファイルで実物の形式 --- */
    FD_SETUP11("", 512, 0x00000200u /* ALLOWMULTISELECT */ |
                            0x00080000u /* EXPLORER */ |
                            0x00001000u /* FILEMUSTEXIST */,
               str_at(23500, "t11"));
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(0, r);
    check(pe_gui_pending() == PE_GUI_Y_FILEDLG,
          "multi-select open dialog yields");
    FD_CLICK11(200, 169); /* a.txt に印 */
    FD_CLICK11(200, 189); /* b.txt に印 */
    check(fill_seen(113, 160, 414, 19, 0x3A6EA5),
          "marked row painted in the multi colour");
    FD_CLICK11(380, 385); /* Open */
    check(FD_TAKE11() == 1 && tres == 1,
          "multi-select take reports OK");
    {
        static const char expect11[] =
            "t11\0" "a.txt\0" "b.txt\0" "\0";
        check(tlen == sizeof(expect11) - 1 &&
                  memcmp(tbuf11, expect11,
                         sizeof(expect11) - 1) == 0,
              "multi-select buffer is dir NUL names NUL NUL");
    }
    check((toe & 0xFFFF) == 4 && (toe >> 16) == 0,
          "multi-select offsets: file at 4, no extension");
    /* --- 複数選択: バッファ不足は部分書き込み無し --- */
    FD_SETUP11("", 12, 0x00000200u, str_at(23500, "t11"));
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(0, r);
    FD_CLICK11(200, 169);
    FD_CLICK11(200, 189);
    FD_CLICK11(380, 385);
    check(FD_TAKE11() == 1 && tres == 0,
          "too-small buffer fails the dialog");
    r = frame_regs(frame, 0x1000 + 2);
    check(pe_win32_dispatch(2, r) == 0x3003,
          "CommDlgExtendedError is FNERR_BUFFERTOOSMALL");
    /* --- 複数選択でも 1 つだけなら単一形式 --- */
    FD_SETUP11("", 512, 0x00000200u, str_at(23500, "t11"));
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(0, r);
    FD_CLICK11(200, 169); /* a.txt だけ */
    FD_CLICK11(380, 385);
    check(FD_TAKE11() == 1 && tres == 1 &&
              strcmp(tbuf11, "t11/a.txt") == 0 &&
              (toe & 0xFFFF) == 4 && (toe >> 16) == 6,
          "single mark keeps the full-path format");
    /* --- 保存の上書き確認: No で戻り Yes で確定 --- */
    FD_SETUP11("about.txt", 512, 0x00000002u /* OVERWRITE */, 0);
    r = frame_regs(frame, 0x1000 + 1); /* GetSaveFileNameA */
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(1, r);
    check(pe_gui_pending() == PE_GUI_Y_FILEDLG,
          "save dialog yields");
    FD_CLICK11(380, 385); /* Save */
    check(FD_TAKE11() == 0, "overwrite prompt holds the result");
    check(fill_seen(224, 277, 88, 26, 0xE1E1E1),
          "overwrite prompt Yes button painted");
    FD_CLICK11(370, 290); /* No */
    check(FD_TAKE11() == 0, "No returns to the dialog");
    FD_CLICK11(380, 385); /* Save again */
    FD_CLICK11(260, 290); /* Yes */
    check(FD_TAKE11() == 1 && tres == 1 &&
              strcmp(tbuf11, "about.txt") == 0,
          "Yes confirms the overwrite");
    /* --- フラグが無ければ確認なしで確定 --- */
    FD_SETUP11("about.txt", 512, 0, 0);
    r = frame_regs(frame, 0x1000 + 1);
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(1, r);
    FD_CLICK11(380, 385);
    check(FD_TAKE11() == 1 && tres == 1,
          "save without the flag confirms at once");
    /* --- OFN_FILEMUSTEXIST: 実在しない名前は確定
     * しない。フラグが無ければ確定できる。 --- */
    FD_SETUP11("", 512, 0x00001000u, 0);
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(0, r);
    for (int i = 0; i < 3; i++) {
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_KEY;
        ev.vk = 0x5A;
        ev.ch = 'z';
        pe_gui_push_input(&ev);
    }
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x0D; /* Enter */
    pe_gui_push_input(&ev);
    check(FD_TAKE11() == 0,
          "FILEMUSTEXIST keeps the dialog open");
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x1B; /* Esc */
    pe_gui_push_input(&ev);
    check(FD_TAKE11() == 1 && tres == 0,
          "Esc cancels the open dialog");
    FD_SETUP11("", 512, 0, 0);
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)ofn11;
    pe_win32_dispatch(0, r);
    for (int i = 0; i < 3; i++) {
        memset(&ev, 0, sizeof(ev));
        ev.kind = PE_IN_KEY;
        ev.vk = 0x5A;
        ev.ch = 'z';
        pe_gui_push_input(&ev);
    }
    memset(&ev, 0, sizeof(ev));
    ev.kind = PE_IN_KEY;
    ev.vk = 0x0D;
    pe_gui_push_input(&ev);
    check(FD_TAKE11() == 1 && tres == 1 &&
              strcmp(tbuf11, "zzz") == 0,
          "without FILEMUSTEXIST a new name confirms");
#undef FD_SETUP11
#undef FD_CLICK11
#undef FD_TAKE11

    /* ---- 段階 12: 検索・項目データ、CF_UNICODETEXT、
     * フォーカス矩形、フォント装飾 ---- */
    pe_set_context(&ginfo, &gpio, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage12 class registered");
    uint64_t win12 = create_app_window(frame, gsargs, 40, 30,
                                       480, 340);
    check(win12 != 0, "stage12 window created");
    int64_t lb12 = create_child(frame, gsargs, win12, "LISTBOX",
                                NULL, 0x50000000, 10, 10, 200,
                                100, 611);
    int64_t lbs12 = create_child(frame, gsargs, win12, "LISTBOX",
                                 NULL, 0x50000002, 220, 10,
                                 200, 100, 615);
    int64_t cb12 = create_child(frame, gsargs, win12, "COMBOBOX",
                                NULL, 0x50000002, 10, 120, 200,
                                120, 612);
    int64_t cbs12 = create_child(frame, gsargs, win12, "COMBOBOX",
                                 NULL, 0x50000102, 220, 120,
                                 200, 120, 616);
    int64_t btn12 = create_child(frame, gsargs, win12, "BUTTON",
                                 "Btn", 0x50010000, 10, 250, 80,
                                 26, 613);
    int64_t ed12 = create_child(frame, gsargs, win12, "EDIT",
                                NULL, 0x50010000, 100, 250, 200,
                                24, 614);
    check(lb12 != 0 && lbs12 != 0 && cb12 != 0 && cbs12 != 0 &&
              btn12 != 0 && ed12 != 0,
          "stage12 children created");

    /* --- LISTBOX の検索 --- */
    send_msg(frame, (uint64_t)lb12, 0x180, 0,
             str_at(9400, "alpha"));
    send_msg(frame, (uint64_t)lb12, 0x180, 0,
             str_at(9400, "beta"));
    send_msg(frame, (uint64_t)lb12, 0x180, 0,
             str_at(9400, "gamma"));
    send_msg(frame, (uint64_t)lb12, 0x180, 0,
             str_at(9400, "alphabet"));
    check(send_msg(frame, (uint64_t)lb12, 0x18F,
                   (uint64_t)-1, str_at(9400, "ALP")) == 0,
          "LB_FINDSTRING prefix is case-insensitive");
    check(send_msg(frame, (uint64_t)lb12, 0x18F, 0,
                   str_at(9400, "alp")) == 3,
          "LB_FINDSTRING continues after the start");
    check(send_msg(frame, (uint64_t)lb12, 0x18F, 3,
                   str_at(9400, "alp")) == 0,
          "LB_FINDSTRING wraps around");
    check(send_msg(frame, (uint64_t)lb12, 0x1A2,
                   (uint64_t)-1, str_at(9400, "ALPHA")) == 0,
          "LB_FINDSTRINGEXACT matches the whole item");
    check(send_msg(frame, (uint64_t)lb12, 0x1A2,
                   (uint64_t)-1, str_at(9400, "alph")) == -1,
          "LB_FINDSTRINGEXACT rejects a prefix");
    check(send_msg(frame, (uint64_t)lb12, 0x18F,
                   (uint64_t)-1, str_at(9400, "zzz")) == -1,
          "LB_FINDSTRING misses return LB_ERR");
    check(send_msg(frame, (uint64_t)ed12, 0x18F,
                   (uint64_t)-1, str_at(9400, "a")) == -1,
          "LB_FINDSTRING on an EDIT is LB_ERR");
    /* 通知を drain してから SELECTSTRING の通知を見る。 */
    for (int i = 0; i < 40; i++) {
        gsargs[5] = 1; /* PM_REMOVE */
        r = frame_regs(frame, 0x1000 + 4);
        r->rcx = msgp;
        if (pe_win32_dispatch(4, r) != 1) {
            break;
        }
    }
    pe_gui_clear_pending();
    check(send_msg(frame, (uint64_t)lb12, 0x18C,
                   (uint64_t)-1, str_at(9400, "gam")) == 2,
          "LB_SELECTSTRING finds gamma");
    check(send_msg(frame, (uint64_t)lb12, 0x188, 0, 0) == 2,
          "LB_SELECTSTRING selected gamma");
    r = frame_regs(frame, 0x1000 + 3); /* GetMessageA */
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x111 &&
              (*(uint64_t *)((uint8_t *)msgp + 16) &
               0xFFFF) == 611 &&
              ((*(uint64_t *)((uint8_t *)msgp + 16) >> 16) &
               0xFFFF) == 1 &&
              *(uint64_t *)((uint8_t *)msgp + 24) ==
                  (uint64_t)lb12,
          "LB_SELECTSTRING notified LBN_SELCHANGE");
    pe_gui_clear_pending();

    /* --- LISTBOX の項目データ (挿入・削除で追随) --- */
    check(send_msg(frame, (uint64_t)lb12, 0x199, 1, 0) == 0,
          "LB_GETITEMDATA defaults to 0");
    check(send_msg(frame, (uint64_t)lb12, 0x19A, 0, 100) == 1,
          "LB_SETITEMDATA returns TRUE");
    send_msg(frame, (uint64_t)lb12, 0x19A, 1, 101);
    send_msg(frame, (uint64_t)lb12, 0x19A, 2, 102);
    send_msg(frame, (uint64_t)lb12, 0x19A, 3, 103);
    check(send_msg(frame, (uint64_t)lb12, 0x199, 3, 0) == 103,
          "LB_GETITEMDATA reads back");
    check(send_msg(frame, (uint64_t)lb12, 0x19A, 99, 1) == -1,
          "LB_SETITEMDATA bad index is LB_ERR");
    check(send_msg(frame, (uint64_t)lb12, 0x199, 99, 0) == -1,
          "LB_GETITEMDATA bad index is LB_ERR");
    check(send_msg(frame, (uint64_t)lb12, 0x181, 1,
                   str_at(9400, "mid")) == 1,
          "LB_INSERTSTRING at 1");
    check(send_msg(frame, (uint64_t)lb12, 0x199, 1, 0) == 0,
          "inserted item data starts at 0");
    check(send_msg(frame, (uint64_t)lb12, 0x199, 2, 0) == 101,
          "item data followed the insert");
    check(send_msg(frame, (uint64_t)lb12, 0x182, 0, 0) == 4,
          "LB_DELETESTRING returns the count");
    check(send_msg(frame, (uint64_t)lb12, 0x199, 0, 0) == 0 &&
              send_msg(frame, (uint64_t)lb12, 0x199, 1, 0) ==
                  101,
          "item data followed the delete");

    /* --- LBS_SORT のソート挿入と項目データの追随 --- */
    check(send_msg(frame, (uint64_t)lbs12, 0x180, 0,
                   str_at(9400, "delta")) == 0,
          "sorted LB first add lands at 0");
    send_msg(frame, (uint64_t)lbs12, 0x19A, 0, 44);
    check(send_msg(frame, (uint64_t)lbs12, 0x180, 0,
                   str_at(9400, "bravo")) == 0,
          "sorted LB add inserts before delta");
    send_msg(frame, (uint64_t)lbs12, 0x19A, 0, 22);
    check(send_msg(frame, (uint64_t)lbs12, 0x180, 0,
                   str_at(9400, "alpha")) == 0,
          "sorted LB add inserts at the head");
    send_msg(frame, (uint64_t)lbs12, 0x19A, 0, 11);
    memset(arena + 9450, 0, 16);
    send_msg(frame, (uint64_t)lbs12, 0x189, 1,
             (uint64_t)(uintptr_t)(arena + 9450));
    check(strcmp((char *)(arena + 9450), "bravo") == 0,
          "LBS_SORT order is alpha bravo delta");
    check(send_msg(frame, (uint64_t)lbs12, 0x199, 0, 0) ==
                  11 &&
              send_msg(frame, (uint64_t)lbs12, 0x199, 2,
                       0) == 44,
          "item data moved with the sorted inserts");
    check(send_msg(frame, (uint64_t)lbs12, 0x181, 0,
                   str_at(9400, "charlie")) == 2,
          "sorted LB insert ignores the index");
    check(send_msg(frame, (uint64_t)lbs12, 0x199, 3, 0) == 44,
          "item data followed the sorted insert");

    /* --- COMBOBOX の検索と項目データ --- */
    send_msg(frame, (uint64_t)cb12, 0x143, 0,
             str_at(9400, "one"));
    send_msg(frame, (uint64_t)cb12, 0x143, 0,
             str_at(9400, "two"));
    send_msg(frame, (uint64_t)cb12, 0x143, 0,
             str_at(9400, "three"));
    check(send_msg(frame, (uint64_t)cb12, 0x14C,
                   (uint64_t)-1, str_at(9400, "tw")) == 1,
          "CB_FINDSTRING prefix");
    check(send_msg(frame, (uint64_t)cb12, 0x158,
                   (uint64_t)-1, str_at(9400, "TWO")) == 1,
          "CB_FINDSTRINGEXACT is case-insensitive");
    check(send_msg(frame, (uint64_t)cb12, 0x158,
                   (uint64_t)-1, str_at(9400, "tw")) == -1,
          "CB_FINDSTRINGEXACT rejects a prefix");
    check(send_msg(frame, (uint64_t)cb12, 0x14C, 2,
                   str_at(9400, "t")) == 1,
          "CB_FINDSTRING wraps around");
    check(send_msg(frame, (uint64_t)lb12, 0x14C,
                   (uint64_t)-1, str_at(9400, "t")) == -1,
          "CB_FINDSTRING on a LISTBOX is CB_ERR");
    for (int i = 0; i < 40; i++) {
        gsargs[5] = 1;
        r = frame_regs(frame, 0x1000 + 4);
        r->rcx = msgp;
        if (pe_win32_dispatch(4, r) != 1) {
            break;
        }
    }
    pe_gui_clear_pending();
    check(send_msg(frame, (uint64_t)cb12, 0x14D,
                   (uint64_t)-1, str_at(9400, "three")) == 2,
          "CB_SELECTSTRING finds three");
    check(send_msg(frame, (uint64_t)cb12, 0x147, 0, 0) == 2,
          "CB_SELECTSTRING selected three");
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x111 &&
              (*(uint64_t *)((uint8_t *)msgp + 16) &
               0xFFFF) == 612 &&
              ((*(uint64_t *)((uint8_t *)msgp + 16) >> 16) &
               0xFFFF) == 1,
          "CB_SELECTSTRING notified CBN_SELCHANGE");
    pe_gui_clear_pending();
    check(send_msg(frame, (uint64_t)cb12, 0x151, 2,
                   0x80000001u) == 1,
          "CB_SETITEMDATA returns TRUE");
    check(send_msg(frame, (uint64_t)cb12, 0x150, 2, 0) ==
              (int64_t)(int32_t)0x80000001u,
          "CB_GETITEMDATA keeps the full 32 bits");
    check(send_msg(frame, (uint64_t)cb12, 0x150, 99, 0) ==
              -1,
          "CB_GETITEMDATA bad index is CB_ERR");

    /* --- CBS_SORT の並べ替えと項目データの追随 --- */
    check(send_msg(frame, (uint64_t)cbs12, 0x143, 0,
                   str_at(9400, "delta")) == 0,
          "sorted CB first add lands at 0");
    send_msg(frame, (uint64_t)cbs12, 0x151, 0, 40);
    check(send_msg(frame, (uint64_t)cbs12, 0x143, 0,
                   str_at(9400, "bravo")) == 0,
          "CBS_SORT inserts bravo before delta");
    send_msg(frame, (uint64_t)cbs12, 0x151, 0, 20);
    check(send_msg(frame, (uint64_t)cbs12, 0x143, 0,
                   str_at(9400, "alpha")) == 0,
          "CBS_SORT inserts alpha at the head");
    send_msg(frame, (uint64_t)cbs12, 0x151, 0, 10);
    check(send_msg(frame, (uint64_t)cbs12, 0x150, 0, 0) ==
                  10 &&
              send_msg(frame, (uint64_t)cbs12, 0x150, 1,
                       0) == 20 &&
              send_msg(frame, (uint64_t)cbs12, 0x150, 2,
                       0) == 40,
          "item data followed the CBS_SORT order");
    check(send_msg(frame, (uint64_t)cbs12, 0x144, 0, 0) == 2,
          "CB_DELETESTRING returns the count");
    check(send_msg(frame, (uint64_t)cbs12, 0x150, 0, 0) == 20,
          "item data followed the combo delete");

    /* --- クリップボード CF_UNICODETEXT --- */
    r = frame_regs(frame, 0x1000 + 26); /* OpenClipboard */
    r->rcx = win12;
    check(pe_win32_dispatch(26, r) == 1, "stage12 clipboard opens");
    r = frame_regs(frame, 0x1000 + 28); /* EmptyClipboard */
    check(pe_win32_dispatch(28, r) == 1, "stage12 clipboard emptied");
    r = frame_regs(frame, 0x1000 + 31);
    r->rcx = 13;
    check(pe_win32_dispatch(31, r) == 0,
          "CF_UNICODETEXT unavailable while empty");
    /* UTF-8 で入れて UTF-16LE で取り出す。 */
    r = frame_regs(frame, 0x1000 + 29); /* SetClipboardData */
    r->rcx = 1;                         /* CF_TEXT */
    r->rdx = str_at(9400, "A\xC3\xA9\xE3\x81\x82");
    check(pe_win32_dispatch(29, r) != 0,
          "SetClipboardData CF_TEXT with UTF-8");
    r = frame_regs(frame, 0x1000 + 31);
    r->rcx = 13;
    check(pe_win32_dispatch(31, r) == 1,
          "CF_UNICODETEXT available after a CF_TEXT set");
    r = frame_regs(frame, 0x1000 + 31);
    r->rcx = 2; /* CF_BITMAP */
    check(pe_win32_dispatch(31, r) == 0,
          "CF_BITMAP still unavailable");
    r = frame_regs(frame, 0x1000 + 30); /* GetClipboardData */
    r->rcx = 13;
    int64_t u16p = pe_win32_dispatch(30, r);
    check(u16p != 0, "GetClipboardData CF_UNICODETEXT");
    const uint16_t *u16v = (const uint16_t *)(uintptr_t)u16p;
    check(u16v[0] == 0x0041 && u16v[1] == 0x00E9 &&
              u16v[2] == 0x3042 && u16v[3] == 0x0000,
          "CF_TEXT converted to UTF-16LE");
    /* UTF-16LE で入れて UTF-8 で取り出す (サロゲート対
     * を含む)。 */
    uint16_t *u16buf = (uint16_t *)(arena + 9500);
    u16buf[0] = 0x0042;
    u16buf[1] = 0x3042;
    u16buf[2] = 0xD83D;
    u16buf[3] = 0xDE00;
    u16buf[4] = 0x0000;
    r = frame_regs(frame, 0x1000 + 29);
    r->rcx = 13;
    r->rdx = (uint64_t)(uintptr_t)u16buf;
    check(pe_win32_dispatch(29, r) != 0,
          "SetClipboardData CF_UNICODETEXT");
    r = frame_regs(frame, 0x1000 + 30);
    r->rcx = 1;
    int64_t t8p = pe_win32_dispatch(30, r);
    check(t8p != 0 &&
              memcmp((const char *)(uintptr_t)t8p,
                     "B\xE3\x81\x82\xF0\x9F\x98\x80", 8) == 0 &&
              ((const char *)(uintptr_t)t8p)[8] == '\0',
          "CF_UNICODETEXT converted to UTF-8");
    r = frame_regs(frame, 0x1000 + 30);
    r->rcx = 13;
    int64_t u16p2 = pe_win32_dispatch(30, r);
    const uint16_t *u16w = (const uint16_t *)(uintptr_t)u16p2;
    check(u16p2 != 0 && u16w[0] == 0x0042 &&
              u16w[1] == 0x3042 && u16w[2] == 0xD83D &&
              u16w[3] == 0xDE00 && u16w[4] == 0x0000,
          "UTF-16LE round trip keeps the surrogate pair");
    /* 単独サロゲートは '?' になる。 */
    u16buf[0] = 0xD83D;
    u16buf[1] = 0x0000;
    r = frame_regs(frame, 0x1000 + 29);
    r->rcx = 13;
    r->rdx = (uint64_t)(uintptr_t)u16buf;
    check(pe_win32_dispatch(29, r) != 0,
          "lone surrogate accepted as '?'");
    r = frame_regs(frame, 0x1000 + 30);
    r->rcx = 1;
    int64_t qp = pe_win32_dispatch(30, r);
    check(qp != 0 &&
              strcmp((const char *)(uintptr_t)qp, "?") == 0,
          "lone surrogate became '?'");
    r = frame_regs(frame, 0x1000 + 27); /* CloseClipboard */
    check(pe_win32_dispatch(27, r) == 1,
          "stage12 clipboard closes");
    r = frame_regs(frame, 0x1000 + 29);
    r->rcx = 13;
    r->rdx = (uint64_t)(uintptr_t)u16buf;
    check(pe_win32_dispatch(29, r) == 0,
          "SetClipboardData CF_UNICODETEXT needs open");

    /* --- フォント装飾 (下線・取消線) --- */
    r = frame_regs(frame, 0x1000 + 9); /* BeginPaint */
    r->rcx = win12;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    int64_t hdc12 = pe_win32_dispatch(9, r);
    check(hdc12 != 0, "stage12 BeginPaint");
    gsargs[5] = 400; /* weight */
    gsargs[6] = 0;   /* italic (未反映) */
    gsargs[7] = 1;   /* underline */
    gsargs[8] = 0;   /* strikeOut */
    r = frame_regs(frame, 0x1000 + UN + 10);
    r->rcx = 32;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 0;
    int64_t fontU = pe_win32_dispatch(UN + 10, r);
    check(fontU != 0, "CreateFontA with underline");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdc12;
    r->rdx = (uint64_t)fontU;
    check(pe_win32_dispatch(UN + 1, r) == 0x8000 + 17,
          "SelectObject underline font");
    memcpy(arena + 9000, "AB", 2);
    gsargs[5] = 2;
    fill_hist_n = 0;
    fake_aa_calls = 0;
    r = frame_regs(frame, 0x1000 + UN + 2); /* TextOutA */
    r->rcx = (uint64_t)hdc12;
    r->rdx = 10;
    r->r8 = 290;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    check(pe_win32_dispatch(UN + 2, r) == 1,
          "TextOutA with the underline font");
    check(fake_aa_calls == 1 && fake_aa_px == 32,
          "underline font drew through the AA path");
    /* 下線: 絶対 (50,320) の 32px の下端内側 =
     * y 349、幅は見積もり 2 文字 x 32 = 64。 */
    check(fill_seen(50, 349, 64, 1, 0x000000),
          "underline drawn under the text");
    check(!fill_seen(50, 336, 64, 1, 0x000000),
          "no strikeout for the underline font");
    /* LOGFONTA の lfStrikeOut で作る。 */
    memset(arena + 9600, 0, 64);
    *(int32_t *)(arena + 9600 + 0) = -20;
    *(int32_t *)(arena + 9600 + 16) = 400;
    arena[9600 + 21] = 0;
    arena[9600 + 22] = 1;
    r = frame_regs(frame, 0x1000 + UN + 11);
    r->rcx = (uint64_t)(uintptr_t)(arena + 9600);
    int64_t fontS = pe_win32_dispatch(UN + 11, r);
    check(fontS != 0 && fontS != fontU,
          "CreateFontIndirectA with strikeout");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdc12;
    r->rdx = (uint64_t)fontS;
    check(pe_win32_dispatch(UN + 1, r) == fontU,
          "SelectObject strikeout font");
    gsargs[5] = 2;
    fill_hist_n = 0;
    fake_aa_calls = 0;
    r = frame_regs(frame, 0x1000 + UN + 2);
    r->rcx = (uint64_t)hdc12;
    r->rdx = 130;
    r->r8 = 290;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    check(pe_win32_dispatch(UN + 2, r) == 1,
          "TextOutA with the strikeout font");
    check(fake_aa_calls == 1 && fake_aa_px == 20,
          "strikeout font drew through the AA path");
    /* 取消線: 絶対 (170,320) の 20px の中央 =
     * y 330、幅 2 文字 x 20 = 40。下線の位置
     * (y 338) には出ない。 */
    check(fill_seen(170, 330, 40, 1, 0x000000),
          "strikeout drawn through the text");
    check(!fill_seen(170, 338, 40, 1, 0x000000),
          "no underline for the strikeout font");
    /* 装飾なしのフォントでは線が出ない。 */
    gsargs[5] = 400;
    gsargs[6] = 0;
    gsargs[7] = 0;
    gsargs[8] = 0;
    r = frame_regs(frame, 0x1000 + UN + 10);
    r->rcx = 32;
    r->rdx = 0;
    r->r8 = 0;
    r->r9 = 0;
    int64_t fontP = pe_win32_dispatch(UN + 10, r);
    check(fontP != 0, "CreateFontA plain");
    r = frame_regs(frame, 0x1000 + UN + 1);
    r->rcx = (uint64_t)hdc12;
    r->rdx = (uint64_t)fontP;
    pe_win32_dispatch(UN + 1, r);
    gsargs[5] = 2;
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + UN + 2);
    r->rcx = (uint64_t)hdc12;
    r->rdx = 250;
    r->r8 = 290;
    r->r9 = (uint64_t)(uintptr_t)(arena + 9000);
    check(pe_win32_dispatch(UN + 2, r) == 1,
          "TextOutA with the plain font");
    check(!fill_seen(290, 349, 64, 1, 0x000000),
          "plain font draws no decoration");
    r = frame_regs(frame, 0x1000 + 10); /* EndPaint */
    r->rcx = win12;
    r->rdx = (uint64_t)(uintptr_t)(arena + 8700);
    pe_win32_dispatch(10, r);
    destroy_app_window(frame, win12);

    /* --- フォーカス矩形 (段階 12、SetFocus のある
     * 段階 9 の文脈で) --- */
    pe_set_context(&ginfo9, &gpio9, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage12 focus class registered");
    uint64_t win12f = create_app_window(frame, gsargs, 40, 30,
                                        480, 340);
    check(win12f != 0, "stage12 focus window created");
    int64_t btn12f = create_child(frame, gsargs, win12f,
                                  "BUTTON", "Btn", 0x50010000,
                                  10, 250, 80, 26, 613);
    int64_t ed12f = create_child(frame, gsargs, win12f, "EDIT",
                                 NULL, 0x50010000, 100, 250,
                                 200, 24, 614);
    check(btn12f != 0 && ed12f != 0,
          "stage12 focus children created");
    /* ボタンは絶対 (50,280) 80x26。内側 2px の点線は
     * (52,282) と (53,282) に 1x1 の黒が出て、(54,282)
     * は空く。下端は y 303。 */
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 55); /* SetFocus */
    r->rcx = (uint64_t)btn12f;
    pe_win32_dispatch(55, r);
    r = frame_regs(frame, 0x1000 + 56); /* GetFocus */
    check(pe_win32_dispatch(56, r) == btn12f,
          "focus is on the button");
    check(fill_seen(52, 282, 1, 1, 0x000000) &&
              fill_seen(53, 282, 1, 1, 0x000000) &&
              !fill_seen(54, 282, 1, 1, 0x000000),
          "focus rect dots on the focused button");
    check(fill_seen(52, 303, 1, 1, 0x000000),
          "focus rect bottom edge on the button");
    /* フォーカスを EDIT へ移すとボタンの矩形は消え、
     * EDIT (絶対 (140,280)) に矩形が出る。 */
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 55);
    r->rcx = (uint64_t)ed12f;
    pe_win32_dispatch(55, r);
    check(!fill_seen(52, 282, 1, 1, 0x000000),
          "focus rect left the button");
    check(fill_seen(142, 282, 1, 1, 0x000000),
          "focus rect on the focused EDIT");
    destroy_app_window(frame, win12f);

    /* ---- 段階 13: 深いサブメニュー、メニューの
     * ニーモニック、小さな API ---- */
    pe_info ginfo13;
    memset(&ginfo13, 0, sizeof(ginfo13));
    ginfo13.image_base = 0x140000000ULL;
    {
        static const char *const N13[] = {
            "RegisterClassExA", "CreateWindowExA",
            "ShowWindow",       "GetMessageA",
            "PeekMessageA",     "TranslateMessage",
            "DispatchMessageA", "PostQuitMessage",
            "InvalidateRect",   "BeginPaint",
            "EndPaint",         "DefWindowProcA",
            "DestroyWindow",    "IsWindow",
            "GetClientRect",    "SetWindowTextA",
            "GetWindowTextA",   "FillRect",
            "SendMessageA",     "MessageBoxA",
            "CreateMenu",       "CreatePopupMenu",
            "AppendMenuA",      "SetMenu",
            "GetMenu",          "DestroyMenu",
            "DrawMenuBar",      "TrackPopupMenu",
            "SetFocus",         "GetFocus",
        };
        for (int i = 0;
             i < (int)(sizeof(N13) / sizeof(N13[0])); i++) {
            memcpy(ginfo13.imports[i].dll, "USER32.dll",
                   11);
            memcpy(ginfo13.imports[i].func, N13[i],
                   strlen(N13[i]) + 1);
            check(pe_import_supported(&ginfo13.imports[i]),
                  "stage13 import recognised");
        }
        memcpy(ginfo13.imports[30].dll, "KERNEL32.dll",
               13);
        memcpy(ginfo13.imports[30].func, "GetLastError",
               13);
        check(pe_import_supported(&ginfo13.imports[30]),
              "stage13 GetLastError recognised");
        ginfo13.import_count = 31;
    }
    pe_set_context(&ginfo13, &gpio, &img);
    compat_reset_state();
    gui_yield_pending = 0;
    r = frame_regs(frame, 0x1000 + 0);
    r->rcx = (uint64_t)(uintptr_t)wc;
    check(pe_win32_dispatch(0, r) >= 0xC000,
          "stage13 class registered");
    uint64_t win13 = create_app_window(frame, gsargs, 40, 30,
                                       480, 340);
    check(win13 != 0, "stage13 window created");
#define DRAIN13()                                                       \
    do {                                                                \
        for (int i = 0; i < 40; i++) {                                  \
            gsargs[5] = 1; /* PM_REMOVE */                              \
            r = frame_regs(frame, 0x1000 + 4);                          \
            r->rcx = msgp;                                              \
            if (pe_win32_dispatch(4, r) != 1) {                         \
                break;                                                  \
            }                                                           \
        }                                                               \
        pe_gui_clear_pending();                                         \
    } while (0)
#define KEY13(vk_, ch_, alt_)                                           \
    do {                                                                \
        memset(&ev, 0, sizeof(ev));                                     \
        ev.kind = PE_IN_KEY;                                            \
        ev.vk = (vk_);                                                  \
        ev.ch = (ch_);                                                  \
        ev.alt = (alt_);                                                \
        pe_gui_push_input(&ev);                                         \
    } while (0)
#define CLICK13(x_, y_)                                                 \
    do {                                                                \
        memset(&ev, 0, sizeof(ev));                                     \
        ev.kind = PE_IN_MOUSE;                                          \
        ev.x = (x_);                                                    \
        ev.y = (y_);                                                    \
        ev.buttons = 0;                                                 \
        pe_gui_push_input(&ev);                                         \
        ev.buttons = 1;                                                 \
        pe_gui_push_input(&ev);                                         \
    } while (0)
#define APP13(menu_, flags_, idn_, text_)                               \
    do {                                                                \
        r = frame_regs(frame, 0x1000 + 22);                             \
        r->rcx = (uint64_t)(menu_);                                     \
        r->rdx = (flags_);                                              \
        r->r8 = (uint64_t)(idn_);                                       \
        r->r9 = (text_) ? str_at(9400, (text_)) : 0;                    \
        pe_win32_dispatch(22, r);                                       \
    } while (0)
#define NEWMENU13(idx_)                                                 \
    (frame_regs(frame, 0x1000 + (idx_)),                                \
     pe_win32_dispatch((idx_), r))
    /* --- 深いサブメニューの連鎖 (9 段分用意する) --- */
    int64_t pm13[10];
    for (int i = 9; i >= 1; i--) {
        pm13[i] = NEWMENU13(21); /* CreatePopupMenu */
        check(pm13[i] != 0, "stage13 popup menu created");
    }
    APP13(pm13[9], 0, 421, "&Bottom");
    APP13(pm13[8], 0x10, pm13[9], "&Next");
    APP13(pm13[8], 0, 408, "&Cmd8");
    for (int i = 7; i >= 1; i--) {
        APP13(pm13[i], 0x10, pm13[i + 1], "&Next");
    }
    int64_t bar13 = NEWMENU13(20); /* CreateMenu */
    check(bar13 != 0, "stage13 menu bar created");
    APP13(bar13, 0x10, pm13[1], "&Deep");
    APP13(bar13, 0, 402, "&Help");
    r = frame_regs(frame, 0x1000 + 23); /* SetMenu */
    r->rcx = win13;
    r->rdx = (uint64_t)bar13;
    check(pe_win32_dispatch(23, r) == 1, "stage13 SetMenu");

    /* バーをクリックして 8 階層まで開く。各階層は
     * Down で項目を選び Right で次を開く。階層の位置は
     * (40,54) から右へ 116px、下へ 2px ずつずれ、画面
     * 右端で x=520 に止まる。 */
    CLICK13(50, 42);
    check(fill_seen(40, 54, 120, 26, 0xF0F0F0),
          "stage13 level 1 popup opened from the bar");
    for (int lv = 0; lv < 7; lv++) {
        KEY13(0x28, 0, 0); /* Down */
        KEY13(0x27, 0, 0); /* Right */
    }
    check(fill_seen(520, 68, 120, 48, 0xF0F0F0),
          "stage13 level 8 popup opened");
    /* 9 階層目は開かず、最後のエラーが 87 になる。 */
    KEY13(0x28, 0, 0); /* Down: "&Next" */
    KEY13(0x0D, 0, 0); /* Enter */
    r = frame_regs(frame, 0x1000 + 30); /* GetLastError */
    check(pe_win32_dispatch(30, r) == 87,
          "stage13 9th level sets last error 87");
    check(!fill_seen(520, 70, 120, 26, 0xF0F0F0),
          "stage13 9th level did not open");
    /* まだ 8 階層目にいる: 2 つ目の項目を実行できる。 */
    DRAIN13();
    KEY13(0x28, 0, 0); /* Down: "&Cmd8" */
    KEY13(0x0D, 0, 0); /* Enter */
    r = frame_regs(frame, 0x1000 + 3); /* GetMessageA */
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x111 &&
              (*(uint64_t *)((uint8_t *)msgp + 16) &
               0xFFFF) == 408,
          "stage13 command at level 8 delivered");
    pe_gui_clear_pending();

    /* --- Esc は 1 階層ずつ閉じる --- */
    CLICK13(50, 42);
    for (int lv = 0; lv < 3; lv++) {
        KEY13(0x28, 0, 0);
        KEY13(0x27, 0, 0);
    }
    check(fill_seen(388, 60, 120, 26, 0xF0F0F0),
          "stage13 level 4 popup opened");
    fill_hist_n = 0;
    KEY13(0x1B, 0, 0); /* Esc: 1 階層だけ戻る */
    KEY13(0x28, 0, 0); /* Down (3 階層目の項目) */
    KEY13(0x27, 0, 0); /* Right: 4 階層目が開き直す */
    check(fill_seen(388, 60, 120, 26, 0xF0F0F0),
          "stage13 Esc closed exactly one level");
    KEY13(0x1B, 0, 0);
    KEY13(0x1B, 0, 0);
    KEY13(0x1B, 0, 0);
    KEY13(0x1B, 0, 0); /* 最後の階層の Esc で全部閉じる */
    DRAIN13();
    KEY13(0x28, 0, 0); /* Down: 窓へ WM_KEYDOWN が届く */
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x100 &&
              *(uint64_t *)((uint8_t *)msgp + 16) == 0x28,
          "stage13 popup fully closed after last Esc");
    pe_gui_clear_pending();

    /* --- ニーモニック --- */
    int64_t file13 = NEWMENU13(21);
    APP13(file13, 0, 301, "&Open");
    APP13(file13, 0, 302, "E&xit");
    APP13(file13, 0, 303, "A&&B");
    int64_t bar13b = NEWMENU13(20);
    APP13(bar13b, 0x10, file13, "&File");
    APP13(bar13b, 0, 304, "A&&B");
    APP13(bar13b, 0, 305, "&Help");
    r = frame_regs(frame, 0x1000 + 23); /* SetMenu */
    r->rcx = win13;
    r->rdx = (uint64_t)bar13b;
    check(pe_win32_dispatch(23, r) == 1,
          "stage13 SetMenu (mnemonics)");
    fill_hist_n = 0;
    r = frame_regs(frame, 0x1000 + 26); /* DrawMenuBar */
    r->rcx = win13;
    pe_win32_dispatch(26, r);
    /* "&File" の F に下線 (絶対 (48,44))。 */
    check(fill_seen(48, 44, 10, 2, 0xFFFFFF),
          "stage13 bar mnemonic underline drawn");
    /* "A&&B" は表示形 "A&B" (幅 64) で測るので、
     * "&Help" の下線は絶対 x=192 に来る。A&&B 自体には
     * ニーモニックが無い (x=128 に下線は出ない)。 */
    check(fill_seen(192, 44, 10, 2, 0xFFFFFF),
          "stage13 && measured by display text");
    check(!fill_seen(128, 44, 10, 2, 0xFFFFFF),
          "stage13 && has no mnemonic underline");
    /* Alt+F で File ポップアップが開く。 */
    KEY13(0x46, 'f', 1);
    check(fill_seen(40, 54, 120, 70, 0xF0F0F0),
          "stage13 Alt+F opened the File popup");
    check(fill_seen(60, 70, 10, 2, 0xFFFFFF),
          "stage13 popup mnemonic underline drawn");
    check(!fill_seen(60, 114, 10, 2, 0xFFFFFF),
          "stage13 no underline under A&B item");
    KEY13(0x28, 0, 0); /* Down: 階層を描き直させる */
    check(strcmp(last_text, "A&B") == 0,
          "stage13 && displays as a literal &");
    /* 開いたメニュー内で x を押すと E&xit が実行される。 */
    DRAIN13();
    KEY13(0x58, 'x', 0);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x111 &&
              (*(uint64_t *)((uint8_t *)msgp + 16) &
               0xFFFF) == 302,
          "stage13 mnemonic executed E&xit");
    pe_gui_clear_pending();
    /* 'b' は "A&&B" のニーモニックにはならない。
     * (窓が dirty だと PeekMessage には WM_PAINT が
     * 合成されて返るので、WM_COMMAND が先頭に来て
     * いないことを見る。) */
    KEY13(0x46, 'f', 1); /* Alt+F で開き直す */
    DRAIN13();
    KEY13(0x42, 'b', 0);
    gsargs[5] = 0; /* PM_NOREMOVE */
    r = frame_regs(frame, 0x1000 + 4); /* PeekMessageA */
    r->rcx = msgp;
    check(pe_win32_dispatch(4, r) != 1 ||
              *(uint32_t *)((uint8_t *)msgp + 8) != 0x111,
          "stage13 b does not trigger A&&B");
    pe_gui_clear_pending();
    KEY13(0x1B, 0, 0); /* Esc で閉じる */
    /* "A&&B" は通常項目としてキー移動+Enter で実行できる。 */
    KEY13(0x46, 'f', 1);
    KEY13(0x28, 0, 0);
    KEY13(0x28, 0, 0);
    KEY13(0x28, 0, 0);
    DRAIN13();
    KEY13(0x0D, 0, 0);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x111 &&
              (*(uint64_t *)((uint8_t *)msgp + 16) &
               0xFFFF) == 303,
          "stage13 A&&B runs as a plain item");
    pe_gui_clear_pending();
    /* Alt+H はバーのコマンド項目を直接実行する。 */
    DRAIN13();
    KEY13(0x48, 'h', 1);
    r = frame_regs(frame, 0x1000 + 3);
    r->rcx = msgp;
    check(pe_win32_dispatch(3, r) == 1 &&
              *(uint32_t *)((uint8_t *)msgp + 8) == 0x111 &&
              (*(uint64_t *)((uint8_t *)msgp + 16) &
               0xFFFF) == 305,
          "stage13 Alt+H executed the bar command");
    pe_gui_clear_pending();
    /* 合うニーモニックが無い Alt+文字は何もしない
     * (コマンドも飛ばず、ポップアップも開かない)。 */
    DRAIN13();
    fill_hist_n = 0;
    KEY13(0x5A, 'z', 1);
    gsargs[5] = 0; /* PM_NOREMOVE */
    r = frame_regs(frame, 0x1000 + 4);
    r->rcx = msgp;
    check(pe_win32_dispatch(4, r) != 1 ||
              *(uint32_t *)((uint8_t *)msgp + 8) != 0x111,
          "stage13 unmatched Alt key is consumed silently");
    check(!fill_covers(45, 60, 0xF0F0F0),
          "stage13 unmatched Alt key opened no popup");
    pe_gui_clear_pending();

    /* --- 小さな API: 行高とドロップ矩形 --- */
    int64_t cb13 = create_child(frame, gsargs, win13,
                                "COMBOBOX", NULL, 0x50000002,
                                10, 120, 200, 120, 711);
    int64_t lb13 = create_child(frame, gsargs, win13,
                                "LISTBOX", NULL, 0x50000000,
                                10, 10, 200, 100, 712);
    int64_t ed13 = create_child(frame, gsargs, win13, "EDIT",
                                NULL, 0x50000000, 230, 10,
                                200, 24, 713);
    check(cb13 != 0 && lb13 != 0 && ed13 != 0,
          "stage13 children created");
    send_msg(frame, (uint64_t)cb13, 0x143, 0,
             str_at(9400, "one"));
    send_msg(frame, (uint64_t)cb13, 0x143, 0,
             str_at(9400, "two"));
    send_msg(frame, (uint64_t)cb13, 0x143, 0,
             str_at(9400, "three"));
    check(send_msg(frame, (uint64_t)cb13, 0x154,
                   (uint64_t)-1, 0) == 24,
          "CB_GETITEMHEIGHT -1 is the edit height");
    check(send_msg(frame, (uint64_t)cb13, 0x154, 0, 0) ==
              20,
          "CB_GETITEMHEIGHT item is the row height");
    check(send_msg(frame, (uint64_t)cb13, 0x154, 2, 0) ==
              20,
          "CB_GETITEMHEIGHT last item");
    check(send_msg(frame, (uint64_t)cb13, 0x154, 3, 0) ==
              -1,
          "CB_GETITEMHEIGHT bad index is CB_ERR");
    check(send_msg(frame, (uint64_t)lb13, 0x154, 0, 0) ==
              -1,
          "CB_GETITEMHEIGHT on a listbox is CB_ERR");
    check(send_msg(frame, (uint64_t)lb13, 0x1A1, 0, 0) ==
              20,
          "LB_GETITEMHEIGHT is the row height");
    check(send_msg(frame, (uint64_t)cb13, 0x1A1, 0, 0) ==
              -1,
          "LB_GETITEMHEIGHT on a combo is LB_ERR");
    check(send_msg(frame, (uint64_t)ed13, 0x1A1, 0, 0) ==
              -1,
          "LB_GETITEMHEIGHT on an EDIT is LB_ERR");
    /* コンボは絶対 (50,150) 200x120、項目 3 つなので
     * リストは (50,174) 200x62、矩形は編集部との和集合
     * (50,150)-(250,236)。 */
    memset(arena + 9600, 0, 16);
    check(send_msg(frame, (uint64_t)cb13, 0x15E, 0,
                   (uint64_t)(uintptr_t)(arena + 9600)) == 1,
          "CB_GETDROPPEDCONTROLRECT returns TRUE");
    check(*(uint32_t *)(arena + 9600) == 50 &&
              *(uint32_t *)(arena + 9604) == 150 &&
              *(uint32_t *)(arena + 9608) == 250 &&
              *(uint32_t *)(arena + 9612) == 236,
          "CB_GETDROPPEDCONTROLRECT geometry");
    fill_hist_n = 0;
    send_msg(frame, (uint64_t)cb13, 0x14F, 1, 0);
    check(fill_seen(50, 174, 200, 62, 0xFFFFFF),
          "stage13 dropped list paints the same rect");
    memset(arena + 9600, 0, 16);
    check(send_msg(frame, (uint64_t)cb13, 0x15E, 0,
                   (uint64_t)(uintptr_t)(arena + 9600)) ==
                  1 &&
              *(uint32_t *)(arena + 9600) == 50 &&
              *(uint32_t *)(arena + 9604) == 150 &&
              *(uint32_t *)(arena + 9608) == 250 &&
              *(uint32_t *)(arena + 9612) == 236,
          "CB_GETDROPPEDCONTROLRECT while dropped");
    send_msg(frame, (uint64_t)cb13, 0x14F, 0, 0);
    check(send_msg(frame, (uint64_t)ed13, 0x15E, 0,
                   (uint64_t)(uintptr_t)(arena + 9600)) ==
              -1,
          "CB_GETDROPPEDCONTROLRECT on an EDIT is CB_ERR");
    check(send_msg(frame, (uint64_t)cb13, 0x15E, 0, 0x10) ==
              0,
          "CB_GETDROPPEDCONTROLRECT bad pointer fails");
    destroy_app_window(frame, win13);
#undef NEWMENU13
#undef APP13
#undef CLICK13
#undef KEY13
#undef DRAIN13

    pe_clear_context();
    compat_clear_ranges();
    printf("pe tests: %d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
