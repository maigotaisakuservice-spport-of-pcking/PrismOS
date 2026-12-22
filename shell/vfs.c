/* PrismOS — 仮想ファイルシステム: RAM 上のファイル置き場。
 * ファイルの中身はアロケータ (カーネルではヒープ) から確保する。 */
#include <stdint.h>

#include "vfs.h"

/* 起動時の組み込みサンプル: 写真アプリ用の小さな BMP と音楽
 * アプリ用の短い WAV、それに動画アプリ用の 24 フレームの
 * PV1 (圧縮動画、320x240、音声つき)。どれも本物のファイルで、1 ファイル
 * 16384 バイトの上限に収まる大きさ。元データは assets/ と
 * scripts/encode-video.py にあり、ここは生成したバイト列。
 * 互換レイヤーの実証ゲスト (hello.elf など 4 本) もここに
 * 入る。元は compat ディレクトリの .s ファイルで、
 * scripts/build-compat-guests.py が shell/sample_compat.h を作る。 */
#include "sample_bmp.h"
#include "sample_pdf.h"
#include "sample_db.h"
#include "sample_repo.h"
#include "sample_pcap.h"
#include "sample_appguests.h"
#include "sample_epub.h"
#include "sample_compat.h"
#include "sample_macho.h"
#include "sample_pe.h"
#include "sample_pe2.h"
#include "sample_pe3.h"
#include "sample_pe4.h"
#include "sample_pe5.h"
#include "sample_mingw.h"
#include "sample_pe6.h"
#include "sample_pe7.h"
#include "sample_pe8.h"
#include "sample_pe9.h"
#include "sample_mingw_thread.h"
#include "sample_c5.h"
#include "sample_ucrtmingw.h"
#include "sample_guipe.h"
#include "sample_evilgui.h"
#include "sample_gui2pe.h"
#include "sample_evilgui2.h"
#include "sample_gui3pe.h"
#include "sample_gui4pe.h"
#include "sample_evilgui4.h"
#include "sample_gui5pe.h"
#include "sample_evilgui5.h"
#include "sample_gui6pe.h"
#include "sample_evilgui6.h"
#include "sample_gui7pe.h"
#include "sample_evilgui7.h"
#include "sample_gui8pe.h"
#include "sample_gui9pe.h"
#include "sample_gui10pe.h"
#include "sample_gui11pe.h"
#include "sample_evilgui8.h"
#include "sample_gui12pe.h"
#include "sample_evilgui9.h"
#include "sample_gui13pe.h"
#include "sample_evilgui10pe.h"
#include "sample_gui14pe.h"
#include "sample_evilgui3.h"
#include "sample_driver.h"
#include "sample_wav.h"
#include "sample_video_pv1.h"

/* inode 表に相当する部分: 名前・中身へのポインタ・大きさだけを
 * 持つ。中身そのものはここには置かない。 */
typedef struct {
    char name[PRISM_VFS_MAX_NAME + 1];
    char *data; /* アロケータから確保した領域 (空ファイルは NULL) */
    size_t size;
    int used;
    uint32_t mtime; /* 更新時刻 (Unix 秒、0 = 未記録) */
} vfs_file;

static vfs_file files[PRISM_VFS_MAX_FILES];
static vfs_file *find_slot(const char *name);
static uint32_t (*vfs_time_fn)(void);

void vfs_set_time_source(uint32_t (*fn)(void)) {
    vfs_time_fn = fn;
}

uint32_t vfs_file_mtime(int index) {
    if (index < 0 || index >= PRISM_VFS_MAX_FILES ||
        !files[index].used) {
        return 0;
    }
    return files[index].mtime;
}

void vfs_set_mtime(const char *name, uint32_t t) {
    vfs_file *f = find_slot(name);
    if (f != NULL) {
        f->mtime = t;
    }
}

static vfs_alloc_fn vfs_alloc;
static vfs_free_fn vfs_free;
static unsigned long vfs_seq;

unsigned long vfs_change_seq(void) {
    return vfs_seq;
}

static size_t vfs_len(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static int vfs_eq(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static void vfs_copy(char *dst, const char *src, size_t cap) {
    size_t i = 0;
    if (cap == 0) {
        return;
    }
    while (i + 1 < cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static int vfs_name_ok(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return 0;
    }
    if (vfs_len(name) > PRISM_VFS_MAX_NAME) {
        return 0;
    }
    /* '/' はディレクトリ区切りとして許可する。ただし
     * 先頭・末尾・連続は不可、各要素が "." や ".." も不可。 */
    size_t comp = 0;
    for (size_t i = 0; ; i++) {
        char c = name[i];
        if (c == '/' || c == '\0') {
            if (comp == 0) {
                return 0;
            }
            if (comp == 1 && name[i - 1] == '.') {
                return 0;
            }
            if (comp == 2 && name[i - 2] == '.' &&
                name[i - 1] == '.') {
                return 0;
            }
            comp = 0;
            if (c == '\0') {
                break;
            }
            continue;
        }
        if (c == '\\' || (unsigned char)c < 0x20) {
            return 0;
        }
        comp++;
    }
    return 1;
}

static vfs_file *find_slot(const char *name) {
    for (int i = 0; i < PRISM_VFS_MAX_FILES; i++) {
        if (files[i].used && vfs_eq(files[i].name, name)) {
            return &files[i];
        }
    }
    return NULL;
}

static void seed(const char *name, const char *content) {
    (void)vfs_write(name, content, vfs_len(content));
}

/* バイナリの組み込みファイル用 (NUL を含むことがあるため)。 */
static void seed_bytes(const char *name, const void *data, size_t len) {
    (void)vfs_write(name, (const char *)data, len);
}

/* 組み込みファイルの正しい中身 (vfs_init と修復で共用する)。
 * ここにあるものだけが「正しい組み込みファイル」で、ユーザーの
 * ファイルはここには無い。 */
static const struct {
    const char *name;
    const char *text;
} builtin_texts[] = {
    { "README.txt",
      "PrismOS 27H1\n"
      "A customizable OS: modern centered UI, Dock and quick search,\n"
      "and a shell with two command styles.\n" },
    { "VERSION", "27H1\n" },
    { "Hello.app/Contents/Info.plist",
      "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
      "<plist version=\"1.0\">\n"
      "<dict>\n"
      "\t<key>CFBundleExecutable</key>\n"
      "\t<string>Hello</string>\n"
      "\t<key>CFBundleName</key>\n"
      "\t<string>Hello</string>\n"
      "\t<key>CFBundleIdentifier</key>\n"
      "\t<string>os.prism.hello</string>\n"
      "</dict>\n"
      "</plist>\n" },
    { "theme.toml",
      "[theme]\n"
      "accent = \"#4CC2FF\"\n"
      "wallpaper = \"prism-dusk.png\"\n"
      "taskbar_position = \"bottom\"\n" },
    { "privacy.txt",
      "PrismOS Privacy Policy\n"
      "\n"
      "PrismOS keeps your data on this device.\n"
      "- Accounts are local only. There is no Prism\n"
      "  account and no cloud sign-in.\n"
      "- PrismOS sends no telemetry: no usage data,\n"
      "  no crash reports, no identifiers leave the\n"
      "  device on their own.\n"
      "- Network features (updates, mail, fetching a\n"
      "  page) connect only to servers you configure,\n"
      "  and only when you use them.\n"
      "- Files at rest are protected with AES-256\n"
      "  encryption tied to your PIN, as described in\n"
      "  the security settings.\n"
      "- Audit logs stay on the device, encrypted.\n"
      "\n"
      "If this policy changes, the change ships with\n"
      "a feature update you choose to apply.\n" },
    { "terms.txt",
      "PrismOS Terms of Use\n"
      "\n"
      "- PrismOS is provided as-is, without warranty\n"
      "  of any kind, to the extent the law allows.\n"
      "- You may install PrismOS on your own devices\n"
      "  and use it for any lawful purpose.\n"
      "- Third-party components keep their own\n"
      "  licenses; see licenses.txt.\n"
      "- Loadable drivers must carry a valid ML-DSA\n"
      "  signature from a root key you control.\n"
      "  Installing a driver is your decision and\n"
      "  your responsibility.\n"
      "- Support is community Q&A on the project\n"
      "  README only.\n" },
    { "licenses.txt",
      "Third-party licenses\n"
      "\n"
      "Japanese font glyphs: Noto Sans CJK Regular,\n"
      "SIL Open Font License 1.1. Full text: OFL-1.1-Noto.txt\n"
      "in the licenses folder of the install image.\n"
      "\n"
      "Bootloader: Limine 8.3.2, BSD 2-Clause License.\n"
      "Full text: BSD-Limine.txt in the same folder.\n"
      "\n"
      "See NOTICE.txt on the install image for details.\n" },
    { "about.txt",
      "PrismOS is built to be customized anywhere:\n"
      "theme, wallpaper, taskbar and Dock from config/theme.toml.\n" },
    { "doc.txt",
      "# Welcome to Docs\n"
      "## Getting started\n"
      "Type text, then use \\ and a key to set the format:\n"
      "- \\ then 1 for a big heading\n"
      "- \\ then 2 for a smaller heading\n"
      "- \\ then - for a bullet line\n"
      "This is **bold text** inside a plain line.\n" },
    { "sample-cert.pem",
      /* 証明書マネージャーの表示確認用サンプル
       * (自己署名の公開証明書のみ。対応する秘密鍵は
       * 存在しない)。 */
      "-----BEGIN CERTIFICATE-----\n"
      "MIIDrDCCApSgAwIBAgIUepcFhewGweGrib4uiAOVfuiDaWYwDQYJKoZIhvcNAQEL\n"
      "BQAwRzELMAkGA1UEBhMCSlAxFzAVBgNVBAoMDlByaXNtT1MgU2FtcGxlMR8wHQYD\n"
      "VQQDDBZzYW1wbGUucHJpc21vcy5leGFtcGxlMB4XDTI2MTIxNzIwMTUzMloXDTM2\n"
      "MTIxNDIwMTUzMlowRzELMAkGA1UEBhMCSlAxFzAVBgNVBAoMDlByaXNtT1MgU2Ft\n"
      "cGxlMR8wHQYDVQQDDBZzYW1wbGUucHJpc21vcy5leGFtcGxlMIIBIjANBgkqhkiG\n"
      "9w0BAQEFAAOCAQ8AMIIBCgKCAQEAwavdKj99HqcadTj1LA8gSUP24obR2qsblgSx\n"
      "XiwlinxmYpoPxMz7Hmbjkg3jIpgN+uZMuJlVRiRmDMKYnvKDMXRZgQXOvOJqumwq\n"
      "+U91zmzjtYubaXr18+MR16E4R84iNKlg2BsOhDGZzZIBFIZLSt8YPdiA0Okdfsv3\n"
      "dGWH/RlfxtALflMPqucJfuMtaR1HQfy5f5rVF3EDF05RfdzfruilSZz3IG8uiw1D\n"
      "BkbypYHyBNG9WmpJI4ySYEq0QxOcRBvv73KwncRMFi7oXUoehvNNzGp8p590dnuM\n"
      "qZd2v2r5loMI0eq/zAbOHMdy/P39Fq0NWVEUW4x9142b0F+96QIDAQABo4GPMIGM\n"
      "MB0GA1UdDgQWBBQn0sEels76R7QMJyCuuMLS6AE3CTAfBgNVHSMEGDAWgBQn0sEe\n"
      "ls76R7QMJyCuuMLS6AE3CTA8BgNVHREENTAzghZzYW1wbGUucHJpc21vcy5leGFt\n"
      "cGxlghN3d3cucHJpc21vcy5leGFtcGxlhwTAAAIKMAwGA1UdEwEB/wQCMAAwDQYJ\n"
      "KoZIhvcNAQELBQADggEBABpw1Ajl0S0GDZF5vTe6COCh80ri4MSkmF2luyhTnR+e\n"
      "JILNfTgKSKEJYETGLYEvRjHn0CIempFruHXvgxDfO8AZA3pQLjFDxTNIEiGwSi01\n"
      "t2fJJ3omNomOlKniqOJFuthfhDcmoXdtj2+zhDHfNt4OjDLMXwhcVbhe/SNVXS9o\n"
      "jXSrAeYmS+Bj2qVu0VNkc5pPJsTyzQXK4UjGkJHQ0BkpSoUKuwnHh9iWkzL1KgZy\n"
      "yveO+AF5fWFr7ITty/4v6x3+fNDxFHZETAprapaaEfEQsKreDwGGS+PmjQryDBXS\n"
      "fIzqPTCASCHtlhw/YTRASR01L5X31xCpUZwIKhYCgjU=\n"
      "-----END CERTIFICATE-----\n" },
    { "slides.txt",
      "Welcome to Slides\n"
      "- Press Ctrl+P to start the slideshow\n"
      "- Tab moves between the title and the bullets\n"
      "===\n"
      "Second Slide\n"
      "- One more point\n" },
};

static const struct {
    const char *name;
    const void *data;
    size_t len;
} builtin_bins[] = {
    { "prism.bmp", prism_sample_bmp, prism_sample_bmp_len },
    { "sample.pdf", prism_sample_pdf, prism_sample_pdf_len },
    { "sample.db", prism_sample_db, prism_sample_db_len },
    { "sample-repo.zip", prism_sample_repo,
      prism_sample_repo_len },
    { "sample.pcap", prism_sample_pcap,
      prism_sample_pcap_len },
    { "melody.wav", melody_sample_wav, melody_sample_wav_len },
    { "sample.epub", sample_epub, sample_epub_len },
    { "vid-01.pv1", prism_sample_vid_pv1_01, prism_sample_vid_pv1_01_len },
    { "vid-02.pv1", prism_sample_vid_pv1_02, prism_sample_vid_pv1_02_len },
    { "vid-03.pv1", prism_sample_vid_pv1_03, prism_sample_vid_pv1_03_len },
    { "vid-04.pv1", prism_sample_vid_pv1_04, prism_sample_vid_pv1_04_len },
    { "vid-05.pv1", prism_sample_vid_pv1_05, prism_sample_vid_pv1_05_len },
    { "vid-06.pv1", prism_sample_vid_pv1_06, prism_sample_vid_pv1_06_len },
    { "vid-07.pv1", prism_sample_vid_pv1_07, prism_sample_vid_pv1_07_len },
    { "vid-08.pv1", prism_sample_vid_pv1_08, prism_sample_vid_pv1_08_len },
    { "vid-09.pv1", prism_sample_vid_pv1_09, prism_sample_vid_pv1_09_len },
    { "vid-10.pv1", prism_sample_vid_pv1_10, prism_sample_vid_pv1_10_len },
    { "vid-11.pv1", prism_sample_vid_pv1_11, prism_sample_vid_pv1_11_len },
    { "vid-12.pv1", prism_sample_vid_pv1_12, prism_sample_vid_pv1_12_len },
    { "vid-13.pv1", prism_sample_vid_pv1_13, prism_sample_vid_pv1_13_len },
    { "vid-14.pv1", prism_sample_vid_pv1_14, prism_sample_vid_pv1_14_len },
    { "vid-15.pv1", prism_sample_vid_pv1_15, prism_sample_vid_pv1_15_len },
    { "vid-16.pv1", prism_sample_vid_pv1_16, prism_sample_vid_pv1_16_len },
    { "vid-17.pv1", prism_sample_vid_pv1_17, prism_sample_vid_pv1_17_len },
    { "vid-18.pv1", prism_sample_vid_pv1_18, prism_sample_vid_pv1_18_len },
    { "vid-19.pv1", prism_sample_vid_pv1_19, prism_sample_vid_pv1_19_len },
    { "vid-20.pv1", prism_sample_vid_pv1_20, prism_sample_vid_pv1_20_len },
    { "vid-21.pv1", prism_sample_vid_pv1_21, prism_sample_vid_pv1_21_len },
    { "vid-22.pv1", prism_sample_vid_pv1_22, prism_sample_vid_pv1_22_len },
    { "vid-23.pv1", prism_sample_vid_pv1_23, prism_sample_vid_pv1_23_len },
    { "vid-24.pv1", prism_sample_vid_pv1_24, prism_sample_vid_pv1_24_len },
    { "hello.elf", compat_guest_hello, compat_guest_hello_len },
    { "sample.drv", sample_driver_pkg, sample_driver_pkg_len },
    { "calc.elf", compat_guest_calc, compat_guest_calc_len },
    { "cat.elf", compat_guest_cat, compat_guest_cat_len },
    { "unsup.elf", compat_guest_unsup, compat_guest_unsup_len },
    { "evil.elf", compat_guest_evil, compat_guest_evil_len },
    { "loop.elf", compat_guest_loop, compat_guest_loop_len },
    { "libguest.so", compat_guest_libguest, compat_guest_libguest_len },
    { "maindyn.elf", compat_guest_maindyn, compat_guest_maindyn_len },
    { "evil2.elf", compat_guest_evil2, compat_guest_evil2_len },
    { "evil3.elf", compat_guest_evil3, compat_guest_evil3_len },
    { "cp.elf", compat_guest_cp, compat_guest_cp_len },
    { "wc.elf", compat_guest_wc, compat_guest_wc_len },
    { "gfxdemo.elf", compat_guest_gfxdemo, compat_guest_gfxdemo_len },
    { "netdemo.elf", compat_guest_netdemo, compat_guest_netdemo_len },
    { "hello-pe.exe", compat_guest_hello_pe, compat_guest_hello_pe_len },
    { "hello2-pe.exe", compat_guest_hello_pe2,
      compat_guest_hello_pe2_len },
    { "hello3-pe.exe", compat_guest_hello_pe3,
      compat_guest_hello_pe3_len },
    { "crt-pe.exe", compat_guest_hello_pe4,
      compat_guest_hello_pe4_len },
    { "evilcrt-pe.exe", compat_guest_evilcrt_pe,
      compat_guest_evilcrt_pe_len },
    { "mingw-pe.exe", compat_guest_mingw_pe,
      compat_guest_mingw_pe_len },
    { "ucrt-pe.exe", compat_guest_ucrt_pe,
      compat_guest_ucrt_pe_len },
    { "evildyn-pe.exe", compat_guest_evildyn_pe,
      compat_guest_evildyn_pe_len },
    { "ucrt-mingw-pe.exe", compat_guest_ucrt_mingw_pe,
      compat_guest_ucrt_mingw_pe_len },
    { "thr-pe.exe", compat_guest_thr_pe,
      compat_guest_thr_pe_len },
    { "evildead-pe.exe", compat_guest_evildead_pe,
      compat_guest_evildead_pe_len },
    { "mingw-thread-pe.exe", compat_guest_mingw_thread_pe,
      compat_guest_mingw_thread_pe_len },
    { "gui-pe.exe", compat_guest_gui_pe, compat_guest_gui_pe_len },
    { "evilgui-pe.exe", compat_guest_evilgui_pe,
      compat_guest_evilgui_pe_len },
    { "gui2-pe.exe", compat_guest_gui2_pe, compat_guest_gui2_pe_len },
    { "evilgui2-pe.exe", compat_guest_evilgui2_pe,
      compat_guest_evilgui2_pe_len },
    { "gui3-pe.exe", compat_guest_gui3_pe, compat_guest_gui3_pe_len },
    { "evilgui3-pe.exe", compat_guest_evilgui3_pe,
      compat_guest_evilgui3_pe_len },
    { "gui4-pe.exe", compat_guest_gui4_pe, compat_guest_gui4_pe_len },
    { "evilgui4-pe.exe", compat_guest_evilgui4_pe,
      compat_guest_evilgui4_pe_len },
    { "gui5-pe.exe", compat_guest_gui5_pe, compat_guest_gui5_pe_len },
    { "evilgui5-pe.exe", compat_guest_evilgui5_pe,
      compat_guest_evilgui5_pe_len },
    { "gui6-pe.exe", compat_guest_gui6_pe, compat_guest_gui6_pe_len },
    { "evilgui6-pe.exe", compat_guest_evilgui6_pe,
      compat_guest_evilgui6_pe_len },
    { "gui7-pe.exe", compat_guest_gui7_pe, compat_guest_gui7_pe_len },
    { "evilgui7-pe.exe", compat_guest_evilgui7_pe,
      compat_guest_evilgui7_pe_len },
    { "gui8-pe.exe", compat_guest_gui8_pe, compat_guest_gui8_pe_len },
    { "evilgui8-pe.exe", compat_guest_evilgui8_pe,
      compat_guest_evilgui8_pe_len },
    { "gui9-pe.exe", compat_guest_gui9_pe, compat_guest_gui9_pe_len },
    { "gui10-pe.exe", compat_guest_gui10_pe,
      compat_guest_gui10_pe_len },
    { "gui11-pe.exe", compat_guest_gui11_pe,
      compat_guest_gui11_pe_len },
    { "gui12-pe.exe", compat_guest_gui12_pe,
      compat_guest_gui12_pe_len },
    { "evilgui9-pe.exe", compat_guest_evilgui9_pe,
      compat_guest_evilgui9_pe_len },
    { "gui13-pe.exe", compat_guest_gui13_pe,
      compat_guest_gui13_pe_len },
    { "evilgui10-pe.exe", compat_guest_evilgui10_pe,
      compat_guest_evilgui10_pe_len },
    { "gui14-pe.exe", compat_guest_gui14_pe,
      compat_guest_gui14_pe_len },
    { "plug.dll", compat_guest_plug_dll,
      compat_guest_plug_dll_len },
    { "dllhost-pe.exe", compat_guest_dllhost_pe,
      compat_guest_dllhost_pe_len },
    { "dlldyn-pe.exe", compat_guest_dlldyn_pe,
      compat_guest_dlldyn_pe_len },
    { "seh-pe.exe", compat_guest_seh_pe,
      compat_guest_seh_pe_len },
    { "evilseh-pe.exe", compat_guest_evilseh_pe,
      compat_guest_evilseh_pe_len },
    { "baddll.dll", compat_guest_baddll_dll,
      compat_guest_baddll_dll_len },
    { "evildllhost-pe.exe", compat_guest_evildllhost_pe,
      compat_guest_evildllhost_pe_len },
    { "brokendll.dll", compat_guest_brokendll_dll,
      compat_guest_brokendll_dll_len },
    { "brokendllhost-pe.exe", compat_guest_brokendllhost_pe,
      compat_guest_brokendllhost_pe_len },
    { "wrapdll.dll", compat_guest_wrapdll_dll,
      compat_guest_wrapdll_dll_len },
    { "wrapdllhost-pe.exe", compat_guest_wrapdllhost_pe,
      compat_guest_wrapdllhost_pe_len },
    { "hugedll.dll", compat_guest_hugedll_dll,
      compat_guest_hugedll_dll_len },
    { "hugedllhost-pe.exe", compat_guest_hugedllhost_pe,
      compat_guest_hugedllhost_pe_len },
    { "cpp-pe.exe", compat_guest_cpp_pe,
      compat_guest_cpp_pe_len },
    { "hello.macho", compat_guest_hello_macho,
      compat_guest_hello_macho_len },
    { "Hello.app/Contents/MacOS/Hello", compat_guest_hello_macho,
      compat_guest_hello_macho_len },
    /* 分離アプリ (GUI セッション用ゲスト)。元は apps/ の
     * .c ファイルで、scripts/build-app-guests.py が作る。 */
    { "app-clock.elf", app_guest_clock, app_guest_clock_len },
    { "app-calendar.elf", app_guest_calendar,
      app_guest_calendar_len },
    { "app-paint.elf", app_guest_paint, app_guest_paint_len },
    { "app-contacts.elf", app_guest_contacts,
      app_guest_contacts_len },
    { "app-photos.elf", app_guest_photos, app_guest_photos_len },
    { "app-music.elf", app_guest_music, app_guest_music_len },
    { "app-notif.elf", app_guest_notif, app_guest_notif_len },
    { "app-recorder.elf", app_guest_recorder,
      app_guest_recorder_len },
    { "app-camera.elf", app_guest_camera, app_guest_camera_len },
    { "app-video.elf", app_guest_video, app_guest_video_len },
    { "app-cards.elf", app_guest_cards, app_guest_cards_len },
    { "app-sheet.elf", app_guest_sheet, app_guest_sheet_len },
    { "app-slides.elf", app_guest_slides, app_guest_slides_len },
    { "app-shooter.elf", app_guest_shooter, app_guest_shooter_len },
    { "app-files.elf", app_guest_files, app_guest_files_len },
    { "app-notes.elf", app_guest_notes, app_guest_notes_len },
    { "app-editor.elf", app_guest_editor, app_guest_editor_len },
    { "app-docs.elf", app_guest_docs, app_guest_docs_len },
    { "app-store.elf", app_guest_store, app_guest_store_len },
    { "app-mail.elf", app_guest_mail, app_guest_mail_len },
    { "app-settings.elf", app_guest_settings,
      app_guest_settings_len },
    { "app-browser.elf", app_guest_browser, app_guest_browser_len },
    { "app-terminal.elf", app_guest_terminal,
      app_guest_terminal_len },
    { "app-installer.elf", app_guest_installer,
      app_guest_installer_len },
    { "app-policy.elf", app_guest_policy, app_guest_policy_len },
    { "app-taskmgr.elf", app_guest_taskmgr, app_guest_taskmgr_len },
    { "app-auditview.elf", app_guest_auditview,
      app_guest_auditview_len },
    { "app-diskmgmt.elf", app_guest_diskmgmt,
      app_guest_diskmgmt_len },
    { "app-devmgr.elf", app_guest_devmgr,
      app_guest_devmgr_len },
    { "app-perfmon.elf", app_guest_perfmon,
      app_guest_perfmon_len },
    { "app-prismsec.elf", app_guest_prismsec,
      app_guest_prismsec_len },
    { "app-calculator.elf", app_guest_calculator,
      app_guest_calculator_len },
    { "app-backup.elf", app_guest_backup,
      app_guest_backup_len },
    { "app-prismv.elf", app_guest_prismv,
      app_guest_prismv_len },
    { "app-archive.elf", app_guest_archive,
      app_guest_archive_len },
    { "app-todo.elf", app_guest_todo, app_guest_todo_len },
    { "app-timetracker.elf", app_guest_timetracker,
      app_guest_timetracker_len },
    { "app-gantt.elf", app_guest_gantt, app_guest_gantt_len },
    { "app-mindmap.elf", app_guest_mindmap,
      app_guest_mindmap_len },
    { "app-diagram.elf", app_guest_diagram,
      app_guest_diagram_len },
    { "app-bizcard.elf", app_guest_bizcard,
      app_guest_bizcard_len },
    { "app-invoice.elf", app_guest_invoice,
      app_guest_invoice_len },
    { "app-pdfview.elf", app_guest_pdfview,
      app_guest_pdfview_len },
    { "app-pdfedit.elf", app_guest_pdfedit,
      app_guest_pdfedit_len },
    { "app-codeedit.elf", app_guest_codeedit,
      app_guest_codeedit_len },
    { "app-regex.elf", app_guest_regex,
      app_guest_regex_len },
    { "app-jsonxml.elf", app_guest_jsonxml,
      app_guest_jsonxml_len },
    { "app-hexedit.elf", app_guest_hexedit,
      app_guest_hexedit_len },
    { "app-diffview.elf", app_guest_diffview,
      app_guest_diffview_len },
    { "app-encode.elf", app_guest_encode,
      app_guest_encode_len },
    { "app-apiclient.elf", app_guest_apiclient,
      app_guest_apiclient_len },
    { "app-dbbrowser.elf", app_guest_dbbrowser,
      app_guest_dbbrowser_len },
    { "app-gitclient.elf", app_guest_gitclient,
      app_guest_gitclient_len },
    { "app-pcapview.elf", app_guest_pcapview,
      app_guest_pcapview_len },
    { "app-startup.elf", app_guest_startup,
      app_guest_startup_len },
    { "app-uninstaller.elf", app_guest_uninstaller,
      app_guest_uninstaller_len },
    { "app-diskusage.elf", app_guest_diskusage,
      app_guest_diskusage_len },
    { "app-filesearch.elf", app_guest_filesearch,
      app_guest_filesearch_len },
    { "app-dupfinder.elf", app_guest_dupfinder,
      app_guest_dupfinder_len },
    { "app-shredder.elf", app_guest_shredder,
      app_guest_shredder_len },
    { "app-sysinfo.elf", app_guest_sysinfo,
      app_guest_sysinfo_len },
    { "app-fontmgr.elf", app_guest_fontmgr,
      app_guest_fontmgr_len },
    { "app-scheduler.elf", app_guest_scheduler,
      app_guest_scheduler_len },
    { "app-cliphist.elf", app_guest_cliphist,
      app_guest_cliphist_len },
    { "app-vault.elf", app_guest_vault,
      app_guest_vault_len },
    { "app-pwgen.elf", app_guest_pwgen,
      app_guest_pwgen_len },
    { "app-filecrypt.elf", app_guest_filecrypt,
      app_guest_filecrypt_len },
    { "app-totpapp.elf", app_guest_totpapp,
      app_guest_totpapp_len },
    { "app-certmgr.elf", app_guest_certmgr,
      app_guest_certmgr_len },
    { "app-firewall.elf", app_guest_firewall,
      app_guest_firewall_len },
    { "app-seccheck.elf", app_guest_seccheck,
      app_guest_seccheck_len },
    { "app-usbkey.elf", app_guest_usbkey,
      app_guest_usbkey_len },
    { "app-auditreport.elf", app_guest_auditreport,
      app_guest_auditreport_len },
    { "app-secnotes.elf", app_guest_secnotes,
      app_guest_secnotes_len },
    { "app-vnc.elf", app_guest_vnc,
      app_guest_vnc_len },
    { "app-ftp.elf", app_guest_ftp,
      app_guest_ftp_len },
    { "app-speed.elf", app_guest_speed,
      app_guest_speed_len },
    { "app-portscan.elf", app_guest_portscan,
      app_guest_portscan_len },
    { "app-dnslook.elf", app_guest_dnslook,
      app_guest_dnslook_len },
    { "app-wol.elf", app_guest_wol,
      app_guest_wol_len },
    { "app-share.elf", app_guest_share,
      app_guest_share_len },
    { "app-traffic.elf", app_guest_traffic,
      app_guest_traffic_len },
    { "app-download.elf", app_guest_download,
      app_guest_download_len },
    { "app-connlist.elf", app_guest_connlist,
      app_guest_connlist_len },
    { "app-videdit.elf", app_guest_videdit,
      app_guest_videdit_len },
    { "app-audedit.elf", app_guest_audedit,
      app_guest_audedit_len },
    { "app-screc.elf", app_guest_screc,
      app_guest_screc_len },
    { "app-shotedit.elf", app_guest_shotedit,
      app_guest_shotedit_len },
    { "app-imgconv.elf", app_guest_imgconv,
      app_guest_imgconv_len },
    { "app-imgshrink.elf", app_guest_imgshrink,
      app_guest_imgshrink_len },
    { "app-photoedit.elf", app_guest_photoedit,
      app_guest_photoedit_len },
    { "app-tagedit.elf", app_guest_tagedit,
      app_guest_tagedit_len },
    { "app-podcast.elf", app_guest_podcast,
      app_guest_podcast_len },
    { "app-medialib.elf", app_guest_medialib,
      app_guest_medialib_len },
    { "app-svgedit.elf", app_guest_svgedit,
      app_guest_svgedit_len },
    { "app-pixeledit.elf", app_guest_pixeledit,
      app_guest_pixeledit_len },
    { "app-palette.elf", app_guest_palette,
      app_guest_palette_len },
    { "app-watermark.elf", app_guest_watermark,
      app_guest_watermark_len },
    { "app-mosaic.elf", app_guest_mosaic,
      app_guest_mosaic_len },
    { "app-gifanim.elf", app_guest_gifanim,
      app_guest_gifanim_len },
    { "app-qrcode.elf", app_guest_qrcode,
      app_guest_qrcode_len },
    { "app-barcode.elf", app_guest_barcode,
      app_guest_barcode_len },
    { "app-model3d.elf", app_guest_model3d,
      app_guest_model3d_len },
    { "app-colorpick.elf", app_guest_colorpick,
      app_guest_colorpick_len },
    { "app-dict.elf", app_guest_dict,
      app_guest_dict_len },
    { "app-flashcard.elf", app_guest_flashcard,
      app_guest_flashcard_len },
    { "app-srs.elf", app_guest_srs,
      app_guest_srs_len },
    { "app-funcgraph.elf", app_guest_funcgraph,
      app_guest_funcgraph_len },
    { "app-unitconv.elf", app_guest_unitconv,
      app_guest_unitconv_len },
    { "app-ptable.elf", app_guest_ptable,
      app_guest_ptable_len },
    { "app-worldmap.elf", app_guest_worldmap,
      app_guest_worldmap_len },
    { "app-typing.elf", app_guest_typing,
      app_guest_typing_len },
    { "app-proglearn.elf", app_guest_proglearn,
      app_guest_proglearn_len },
    { "app-books.elf", app_guest_books,
      app_guest_books_len },
    { "app-reader.elf", app_guest_reader,
      app_guest_reader_len },
    { "app-magnify.elf", app_guest_magnify,
      app_guest_magnify_len },
    { "app-oskapp.elf", app_guest_oskapp,
      app_guest_oskapp_len },
    { "app-transcribe.elf", app_guest_transcribe,
      app_guest_transcribe_len },
    { "app-keyremap.elf", app_guest_keyremap,
      app_guest_keyremap_len },
    { "app-cvdsim.elf", app_guest_cvdsim,
      app_guest_cvdsim_len },
    { "app-pointer.elf", app_guest_pointer,
      app_guest_pointer_len },
    { "app-braille.elf", app_guest_braille,
      app_guest_braille_len },
    { "app-captions.elf", app_guest_captions,
      app_guest_captions_len },
    { "app-gesture.elf", app_guest_gesture,
      app_guest_gesture_len },
    { "app-kakeibo.elf", app_guest_kakeibo,
      app_guest_kakeibo_len },
    { "app-health.elf", app_guest_health,
      app_guest_health_len },
    { "app-recipe.elf", app_guest_recipe,
      app_guest_recipe_len },
    { "app-weather.elf", app_guest_weather,
      app_guest_weather_len },
    { "app-offmap.elf", app_guest_offmap,
      app_guest_offmap_len },
    { "app-worldclock.elf", app_guest_worldclock,
      app_guest_worldclock_len },
    { "app-pomodoro.elf", app_guest_pomodoro,
      app_guest_pomodoro_len },
    { "app-roulette.elf", app_guest_roulette,
      app_guest_roulette_len },
    { "app-epub.elf", app_guest_epub,
      app_guest_epub_len },
    { "app-boardgames.elf", app_guest_boardgames,
      app_guest_boardgames_len },
    { "app-crash.elf", app_guest_crash, app_guest_crash_len },
};

void vfs_set_allocator(vfs_alloc_fn alloc, vfs_free_fn free_fn) {
    vfs_alloc = alloc;
    vfs_free = free_fn;
}

void vfs_init(void) {
    for (int i = 0; i < PRISM_VFS_MAX_FILES; i++) {
        if (files[i].used && files[i].data != NULL && vfs_free != NULL) {
            vfs_free(files[i].data);
        }
        files[i].used = 0;
        files[i].size = 0;
        files[i].data = NULL;
        files[i].name[0] = '\0';
    }
    if (vfs_alloc == NULL) {
        return; /* アロケータ未設定: ファイルは作れない */
    }
    for (size_t i = 0;
         i < sizeof(builtin_texts) / sizeof(builtin_texts[0]); i++) {
        seed(builtin_texts[i].name, builtin_texts[i].text);
    }
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]); i++) {
        seed_bytes(builtin_bins[i].name, builtin_bins[i].data,
                   builtin_bins[i].len);
    }
    vfs_seq++;
}

int vfs_is_builtin(const char *name) {
    if (name == NULL) {
        return 0;
    }
    for (size_t i = 0;
         i < sizeof(builtin_texts) / sizeof(builtin_texts[0]); i++) {
        if (vfs_eq(name, builtin_texts[i].name)) {
            return 1;
        }
    }
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]); i++) {
        if (vfs_eq(name, builtin_bins[i].name)) {
            return 1;
        }
    }
    return 0;
}

/* 分離アプリのゲスト (app-*.elf) で、中身が組み込みのまま
 * 変わっていないものを判定する。ゲストはカーネルイメージの
 * 一部であり、VFS の組み込みコピーから常に読み出せるので、
 * ディスクへ書き戻す必要が無い (ディスクのファイル表は
 * 128 件までで、組み込みファイルだけでほぼ埋まってしまう
 * ため、ゲストを書き戻すと利用者ファイルが作れなくなる。
 * persist の同期がこの判定を使う)。同名でも中身が書き
 * 換えられていれば 0 を返し、通常通り保存される。 */
int vfs_is_unmodified_app_guest(const char *name) {
    if (name == NULL) {
        return 0;
    }
    size_t nl = vfs_len(name);
    if (nl < 9 || name[0] != 'a' || name[1] != 'p' ||
        name[2] != 'p' || name[3] != '-' ||
        name[nl - 4] != '.' || name[nl - 3] != 'e' ||
        name[nl - 2] != 'l' || name[nl - 1] != 'f') {
        return 0;
    }
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]); i++) {
        if (!vfs_eq(name, builtin_bins[i].name)) {
            continue;
        }
        size_t len = 0;
        const char *data = vfs_read_ptr(name, &len);
        if (data == NULL || len != builtin_bins[i].len) {
            return 0;
        }
        const uint8_t *a = (const uint8_t *)data;
        const uint8_t *b = (const uint8_t *)builtin_bins[i].data;
        for (size_t j = 0; j < len; j++) {
            if (a[j] != b[j]) {
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

int vfs_is_unmodified_builtin(const char *name) {
    if (name == NULL) {
        return 0;
    }
    size_t len = 0;
    const char *data = vfs_read_ptr(name, &len);
    if (data == NULL) {
        return 0;
    }
    for (size_t i = 0;
         i < sizeof(builtin_texts) / sizeof(builtin_texts[0]);
         i++) {
        if (!vfs_eq(name, builtin_texts[i].name)) {
            continue;
        }
        const char *want = builtin_texts[i].text;
        if (len != vfs_len(want)) {
            return 0;
        }
        for (size_t j = 0; j < len; j++) {
            if (data[j] != want[j]) {
                return 0;
            }
        }
        return 1;
    }
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]);
         i++) {
        if (!vfs_eq(name, builtin_bins[i].name)) {
            continue;
        }
        if (len != builtin_bins[i].len) {
            return 0;
        }
        const uint8_t *a = (const uint8_t *)data;
        const uint8_t *b = (const uint8_t *)builtin_bins[i].data;
        for (size_t j = 0; j < len; j++) {
            if (a[j] != b[j]) {
                return 0;
            }
        }
        return 1;
    }
    return 0;
}

/* 組み込みファイルだけを正しい中身に戻す (回復モードの修復用)。
 * 無いものは作り、中身が違うものは書き直す。ユーザーのファイルは
 * 一切触らない。直したファイルの数を返す。アロケータ未設定の
 * 場合は -1。 */
int vfs_repair_builtins(void) {
    if (vfs_alloc == NULL) {
        return -1;
    }
    int fixed = 0;
    for (size_t i = 0;
         i < sizeof(builtin_texts) / sizeof(builtin_texts[0]); i++) {
        const char *name = builtin_texts[i].name;
        const char *want = builtin_texts[i].text;
        size_t want_len = vfs_len(want);
        size_t have_len = 0;
        const char *have = vfs_read_ptr(name, &have_len);
        int ok = 0;
        if (have != NULL && have_len == want_len) {
            ok = 1;
            for (size_t j = 0; j < want_len; j++) {
                if (have[j] != want[j]) {
                    ok = 0;
                    break;
                }
            }
        }
        if (!ok) {
            if (vfs_write(name, want, want_len) == 0) {
                fixed++;
            }
        }
    }
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]); i++) {
        const char *name = builtin_bins[i].name;
        const uint8_t *want = (const uint8_t *)builtin_bins[i].data;
        size_t want_len = builtin_bins[i].len;
        size_t have_len = 0;
        const char *have = vfs_read_ptr(name, &have_len);
        int ok = 0;
        if (have != NULL && have_len == want_len) {
            ok = 1;
            for (size_t j = 0; j < want_len; j++) {
                if ((uint8_t)have[j] != want[j]) {
                    ok = 0;
                    break;
                }
            }
        }
        if (!ok) {
            if (vfs_write(name, (const char *)want, want_len) == 0) {
                fixed++;
            }
        }
    }
    return fixed;
}

/* 分離アプリのゲスト (app-*.elf) だけを修復する。
 * ゲストはカーネルイメージの一部で、利用者が編集・削除
 * する対象ではない (ストアの取り外しは記録の削除で、
 * ELF 自体は消さない)。persist_load がディスクの内容
 * で VFS を置き換えるとゲストが消えてしまい、分離版が
 * 動かなくなるため、ディスク読み込みの直後に呼ぶ。
 * 対象は app-*.elf のみ: サンプル (prism.bmp や
 * hello.elf など) やテキストの組み込みは含めない。
 * 最小構成のインストールではそれらが無いのが正しい
 * ため、戻してはいけない。 */
int vfs_repair_app_guests(void) {
    if (vfs_alloc == NULL) {
        return -1;
    }
    int fixed = 0;
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]); i++) {
        const char *name = builtin_bins[i].name;
        /* app-*.elf のみ (vfs_is_unmodified_app_guest
         * と同じ名前規則)。 */
        size_t nl = vfs_len(name);
        if (nl < 9 || name[0] != 'a' || name[1] != 'p' ||
            name[2] != 'p' || name[3] != '-' ||
            name[nl - 4] != '.' || name[nl - 3] != 'e' ||
            name[nl - 2] != 'l' || name[nl - 1] != 'f') {
            continue;
        }
        const uint8_t *want = (const uint8_t *)builtin_bins[i].data;
        size_t want_len = builtin_bins[i].len;
        size_t have_len = 0;
        const char *have = vfs_read_ptr(name, &have_len);
        int ok = 0;
        if (have != NULL && have_len == want_len) {
            ok = 1;
            for (size_t j = 0; j < want_len; j++) {
                if ((uint8_t)have[j] != want[j]) {
                    ok = 0;
                    break;
                }
            }
        }
        if (!ok) {
            if (vfs_write(name, (const char *)want, want_len) == 0) {
                fixed++;
            }
        }
    }
    return fixed;
}

int vfs_builtin_count(void) {
    return (int)(sizeof(builtin_texts) /
                 sizeof(builtin_texts[0])) +
           (int)(sizeof(builtin_bins) /
                 sizeof(builtin_bins[0]));
}

const char *vfs_builtin_name(int index) {
    int texts = (int)(sizeof(builtin_texts) /
                      sizeof(builtin_texts[0]));
    if (index < 0) {
        return NULL;
    }
    if (index < texts) {
        return builtin_texts[index].name;
    }
    index -= texts;
    if (index < (int)(sizeof(builtin_bins) /
                      sizeof(builtin_bins[0]))) {
        return builtin_bins[index].name;
    }
    return NULL;
}

static int name_in_list(const char *name, const char *list,
                        size_t list_len) {
    size_t nl = vfs_len(name);
    size_t i = 0;
    while (i < list_len) {
        size_t j = i;
        while (j < list_len && list[j] != '\n') {
            j++;
        }
        if (j - i == nl) {
            size_t k = 0;
            while (k < nl && list[i + k] == name[k]) {
                k++;
            }
            if (k == nl) {
                return 1;
            }
        }
        i = j + 1;
    }
    return 0;
}

int vfs_restore_missing_builtins(const char *deleted,
                                 size_t deleted_len) {
    if (vfs_alloc == NULL) {
        return -1;
    }
    int fixed = 0;
    for (size_t i = 0;
         i < sizeof(builtin_texts) / sizeof(builtin_texts[0]);
         i++) {
        const char *name = builtin_texts[i].name;
        if (vfs_exists(name) ||
            (deleted != NULL &&
             name_in_list(name, deleted, deleted_len))) {
            continue;
        }
        if (vfs_write(name, builtin_texts[i].text,
                      vfs_len(builtin_texts[i].text)) == 0) {
            fixed++;
        }
    }
    for (size_t i = 0;
         i < sizeof(builtin_bins) / sizeof(builtin_bins[0]);
         i++) {
        const char *name = builtin_bins[i].name;
        if (vfs_exists(name) ||
            (deleted != NULL &&
             name_in_list(name, deleted, deleted_len))) {
            continue;
        }
        if (vfs_write(name,
                      (const char *)builtin_bins[i].data,
                      builtin_bins[i].len) == 0) {
            fixed++;
        }
    }
    return fixed;
}

int vfs_file_count(void) {
    int n = 0;
    for (int i = 0; i < PRISM_VFS_MAX_FILES; i++) {
        if (files[i].used) {
            n++;
        }
    }
    return n;
}

const char *vfs_file_name(int index) {
    int seen = 0;
    for (int i = 0; i < PRISM_VFS_MAX_FILES; i++) {
        if (!files[i].used) {
            continue;
        }
        if (seen == index) {
            return files[i].name;
        }
        seen++;
    }
    return NULL;
}

int vfs_exists(const char *name) {
    return find_slot(name) != NULL;
}

const char *vfs_read_ptr(const char *name, size_t *out_len) {
    vfs_file *f = find_slot(name);
    if (f == NULL) {
        return NULL;
    }
    if (out_len != NULL) {
        *out_len = f->size;
    }
    return f->data;
}

int vfs_write(const char *name, const char *data, size_t len) {
    if (!vfs_name_ok(name)) {
        return -3;
    }
    if (len > PRISM_VFS_MAX_FILE_SIZE) {
        return -1;
    }
    if (vfs_alloc == NULL) {
        return -4;
    }
    vfs_file *f = find_slot(name);
    if (f == NULL) {
        for (int i = 0; i < PRISM_VFS_MAX_FILES; i++) {
            if (!files[i].used) {
                f = &files[i];
                break;
            }
        }
        if (f == NULL) {
            return -2;
        }
    }
    /* 新しい中身を先に確保してから、古い中身を解放する。
     * 確保に失敗したら、既存ファイルはそのまま残す。 */
    char *buf = NULL;
    if (len > 0) {
        buf = (char *)vfs_alloc(len);
        if (buf == NULL) {
            return -4;
        }
        for (size_t i = 0; i < len; i++) {
            buf[i] = data[i];
        }
    }
    if (f->data != NULL && vfs_free != NULL) {
        vfs_free(f->data);
    }
    /* 新規スロットの場合のみここで使用中にして名前を入れる。
     * 既存ファイルの上書きでは名前は変わらない。 */
    if (!f->used) {
        f->used = 1;
        vfs_copy(f->name, name, sizeof(f->name));
    }
    f->data = buf;
    f->size = len;
    if (vfs_time_fn != NULL) {
        f->mtime = vfs_time_fn();
    }
    vfs_seq++;
    return 0;
}

int vfs_delete(const char *name) {
    vfs_file *f = find_slot(name);
    if (f == NULL) {
        return -1;
    }
    if (f->data != NULL && vfs_free != NULL) {
        vfs_free(f->data);
    }
    f->used = 0;
    f->size = 0;
    f->mtime = 0;
    f->data = NULL;
    f->name[0] = '\0';
    vfs_seq++;
    return 0;
}
