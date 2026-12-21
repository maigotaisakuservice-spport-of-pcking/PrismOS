/* PrismOS — PE パーサーと Win32 コンソールサブセット。 */
#include "pe.h"

#include "string.h"
#include "vfs.h"

/* ---- 小さな読み取りヘルパー (範囲検査つき) ---- */

static int rd16(const uint8_t *d, size_t len, size_t off,
                uint16_t *out) {
    if (off + 2 > len) {
        return -1;
    }
    *out = (uint16_t)(d[off] | (d[off + 1] << 8));
    return 0;
}

static int rd32(const uint8_t *d, size_t len, size_t off,
                uint32_t *out) {
    if (off + 4 > len) {
        return -1;
    }
    *out = (uint32_t)d[off] | ((uint32_t)d[off + 1] << 8) |
           ((uint32_t)d[off + 2] << 16) |
           ((uint32_t)d[off + 3] << 24);
    return 0;
}

static int rd64(const uint8_t *d, size_t len, size_t off,
                uint64_t *out) {
    uint32_t lo, hi;
    if (rd32(d, len, off, &lo) != 0 ||
        rd32(d, len, off + 4, &hi) != 0) {
        return -1;
    }
    *out = (uint64_t)lo | ((uint64_t)hi << 32);
    return 0;
}

/* RVA の指す文字列をバッファへ写す。 */
static int copy_cstr(const pe_info *info, const uint8_t *data,
                     size_t len, uint32_t rva, char *out,
                     size_t cap) {
    uint32_t off;
    if (pe_rva_to_offset(info, data, len, rva, &off) != 0) {
        return -1;
    }
    size_t i = 0;
    while (i + 1 < cap) {
        if (off + i >= len) {
            return -1;
        }
        out[i] = (char)data[off + i];
        if (out[i] == '\0') {
            return 0;
        }
        i++;
    }
    return -1;
}

int pe_rva_to_offset(const pe_info *info, const uint8_t *data,
                     size_t len, uint32_t rva, uint32_t *out_off) {
    (void)data;
    (void)len;
    /* ヘッダ領域 (SizeOfHeaders の内側) はそのまま。 */
    for (int i = 0; i < info->section_count; i++) {
        const pe_section *s = &info->sections[i];
        uint32_t span = s->raw_size;
        if (rva >= s->vaddr && rva - s->vaddr < span) {
            *out_off = s->raw_ptr + (rva - s->vaddr);
            return 0;
        }
    }
    if (rva < 0x1000) {
        *out_off = rva; /* ヘッダはファイル先頭に同じ配置 */
        return 0;
    }
    return -1;
}

const char *pe_error(int rc) {
    switch (rc) {
    case -1:
        return "not a PE file (bad signature)";
    case -2:
        return "not a 64-bit PE (machine is not x86-64)";
    case -3:
        return "truncated PE file";
    case -4:
        return "too many sections or imports";
    case -5:
        return "bad PE layout (entry or size out of range)";
    default:
        return "unknown PE error";
    }
}

int pe_parse(const uint8_t *data, size_t len, pe_info *out) {
    if (data == NULL || out == NULL || len < 0x40) {
        return -3;
    }
    memset(out, 0, sizeof(*out));
    if (data[0] != 'M' || data[1] != 'Z') {
        return -1;
    }
    uint32_t nt_off;
    if (rd32(data, len, 0x3C, &nt_off) != 0 ||
        (uint64_t)nt_off + 24 > (uint64_t)len) {
        return -3;
    }
    uint32_t sig;
    if (rd32(data, len, nt_off, &sig) != 0 || sig != 0x00004550u) {
        return -1;
    }
    uint16_t machine, nsec, opt_size;
    if (rd16(data, len, nt_off + 4, &machine) != 0 ||
        rd16(data, len, nt_off + 6, &nsec) != 0 ||
        rd16(data, len, nt_off + 20, &opt_size) != 0) {
        return -3;
    }
    if (machine != 0x8664) {
        return -2;
    }
    if (nsec > PE_MAX_SECTIONS) {
        return -4;
    }
    size_t opt = (size_t)nt_off + 24;
    if ((uint64_t)opt + opt_size > (uint64_t)len || opt_size < 112) {
        return -3;
    }
    uint16_t magic;
    if (rd16(data, len, opt, &magic) != 0 || magic != 0x20B) {
        return -2; /* PE32 (32bit) は対象外 */
    }
    uint32_t entry, size_image, n_rva;
    uint64_t image_base;
    uint32_t dir_import_rva = 0, dir_reloc_rva = 0,
             dir_reloc_size = 0;
    uint32_t dir_tls_rva = 0;
    uint32_t dir_export_rva = 0, dir_export_size = 0;
    uint32_t dir_pdata_rva = 0, dir_pdata_size = 0;
    uint16_t file_chars = 0;
    rd16(data, len, nt_off + 22, &file_chars);
    out->is_dll = (file_chars & 0x2000u) != 0;
    if (rd32(data, len, opt + 16, &entry) != 0 ||
        rd64(data, len, opt + 24, &image_base) != 0 ||
        rd32(data, len, opt + 56, &size_image) != 0 ||
        rd32(data, len, opt + 60, &out->size_of_headers) != 0 ||
        rd16(data, len, opt + 68, &out->subsystem) != 0 ||
        rd64(data, len, opt + 72, &out->size_of_stack_reserve) !=
            0 ||
        rd32(data, len, opt + 108, &n_rva) != 0) {
        return -3;
    }
    if (n_rva > 0 && opt + 112 + 8 <= opt + opt_size) {
        rd32(data, len, opt + 112 + 0, &dir_export_rva);
        rd32(data, len, opt + 112 + 4, &dir_export_size);
    }
    if (n_rva > 3 && opt + 112 + 32 <= opt + opt_size) {
        rd32(data, len, opt + 112 + 24, &dir_pdata_rva);
        rd32(data, len, opt + 112 + 28, &dir_pdata_size);
    }
    if (n_rva > 1 && opt + 112 + 16 <= opt + opt_size) {
        rd32(data, len, opt + 112 + 8, &dir_import_rva);
    }
    if (n_rva > 5 && opt + 112 + 48 <= opt + opt_size) {
        rd32(data, len, opt + 112 + 40, &dir_reloc_rva);
        rd32(data, len, opt + 112 + 44, &dir_reloc_size);
    }
    if (n_rva > 9 && opt + 112 + 80 <= opt + opt_size) {
        rd32(data, len, opt + 112 + 72, &dir_tls_rva);
    }
    if (size_image == 0 || size_image > 256u * 1024 * 1024 ||
        entry >= size_image) {
        return -5;
    }
    /* SizeOfHeaders がファイル長を超える細工 PE を拒否する
     * (ペンテスト F2)。run_pe はこの長さだけヘッダ領域を写す
     * ため、受理するとファイルバッファの外を読む。 */
    if ((uint64_t)out->size_of_headers > (uint64_t)len) {
        return -3;
    }
    out->image_base = image_base;
    out->entry_rva = entry;
    out->size_of_image = size_image;
    out->reloc_rva = dir_reloc_rva;
    out->reloc_size = dir_reloc_size;
    /* エクスポートと .pdata (段階 C5): イメージ範囲の
     * 内側にあることだけをここで確かめる (中身の検査は
     * 使う側が読みながら行う)。 */
    if (dir_export_rva != 0) {
        if (dir_export_rva >= size_image ||
            dir_export_size > size_image - dir_export_rva ||
            dir_export_size < 40) {
            return -5;
        }
        out->export_rva = dir_export_rva;
        out->export_size = dir_export_size;
    }
    if (dir_pdata_rva != 0) {
        if (dir_pdata_rva >= size_image ||
            dir_pdata_size > size_image - dir_pdata_rva ||
            (dir_pdata_size % 12) != 0) {
            return -5;
        }
        out->pdata_rva = dir_pdata_rva;
        out->pdata_size = dir_pdata_size;
    }
    out->section_count = nsec;
    size_t sec_off = opt + opt_size;
    for (int i = 0; i < nsec; i++) {
        size_t so = sec_off + (size_t)i * 40;
        if (so + 40 > len) {
            return -3;
        }
        pe_section *s = &out->sections[i];
        memcpy(s->name, data + so, 8);
        s->name[8] = '\0';
        rd32(data, len, so + 8, &s->vsize);
        rd32(data, len, so + 12, &s->vaddr);
        rd32(data, len, so + 16, &s->raw_size);
        rd32(data, len, so + 20, &s->raw_ptr);
        rd32(data, len, so + 36, &s->chars);
        /* raw_ptr + raw_size は 64 ビットで計算する。32 ビットの
         * ままだと合計が巻き戻り (例: 0xFFFFFFF0 + 0x20 → 0x10)、
         * 範囲外セクションが検査を通ってしまう (ペンテスト F2)。 */
        if (s->raw_size > 0 &&
            (uint64_t)s->raw_ptr + (uint64_t)s->raw_size >
                (uint64_t)len) {
            return -3;
        }
    }
    /* インポート: ディスクリプタを歩く。 */
    out->import_count = 0;
    if (dir_import_rva != 0) {
        uint32_t desc_off;
        if (pe_rva_to_offset(out, data, len, dir_import_rva,
                             &desc_off) != 0) {
            return -5;
        }
        int desc_done = 0;
        for (int d = 0; d < PE_MAX_IMPORT_DLLS; d++) {
            size_t dof = desc_off + (size_t)d * 20;
            uint32_t oft, name_rva, ft;
            if (rd32(data, len, dof, &oft) != 0 ||
                rd32(data, len, dof + 12, &name_rva) != 0 ||
                rd32(data, len, dof + 16, &ft) != 0) {
                return -3;
            }
            if (oft == 0 && name_rva == 0 && ft == 0) {
                desc_done = 1;
                break; /* 終端 */
            }
            char dll[PE_DLL_NAME_LEN];
            if (copy_cstr(out, data, len, name_rva, dll,
                          sizeof(dll)) != 0) {
                return -5;
            }
            uint32_t thunk_rva = (oft != 0) ? oft : ft;
            int thunk_done = 0;
            for (int t = 0; t < PE_MAX_THUNKS; t++) {
                uint32_t t_off;
                /* thunk_rva + t*8 の 32 ビット巻き戻しを防ぐ。 */
                if ((uint64_t)thunk_rva + (uint64_t)t * 8 >
                    0xFFFFFFFFu) {
                    return -5;
                }
                if (pe_rva_to_offset(out, data, len,
                                     thunk_rva + (uint32_t)t * 8,
                                     &t_off) != 0) {
                    return -5;
                }
                uint64_t val;
                if (rd64(data, len, t_off, &val) != 0) {
                    return -3;
                }
                if (val == 0) {
                    thunk_done = 1;
                    break;
                }
                if (out->import_count >= PE_MAX_IMPORTS) {
                    return -4;
                }
                pe_import *imp =
                    &out->imports[out->import_count];
                memset(imp, 0, sizeof(*imp));
                memcpy(imp->dll, dll, sizeof(imp->dll));
                imp->iat_rva = ft + (uint32_t)t * 8;
                if ((val >> 63) != 0) {
                    imp->by_ordinal = 1;
                    imp->ordinal = (uint16_t)(val & 0xFFFF);
                } else {
                    /* hint (2 バイト) の後に名前。 */
                    if (copy_cstr(out, data, len,
                                  (uint32_t)val + 2, imp->func,
                                  sizeof(imp->func)) != 0) {
                        return -5;
                    }
                }
                out->import_count++;
            }
            if (!thunk_done) {
                return -4; /* thunk 列が上限内で終わらない */
            }
        }
        if (!desc_done) {
            return -4; /* ディスクリプタ列が上限内で終わらない */
        }
    }
    /* TLS ディレクトリ (段階 C1): テンプレートの範囲、
     * _tls_index の位置、コールバック配列を読む。フィールド
     * は仮想アドレスなのでイメージベースを引いて RVA に
     * 直し、イメージの外を指すものは可視に拒否する。
     * コールバックの呼び出しはここではしない (段階 C2)。 */
    if (dir_tls_rva != 0) {
        uint32_t tls_off;
        if (pe_rva_to_offset(out, data, len, dir_tls_rva,
                             &tls_off) != 0) {
            return -5;
        }
        uint64_t t_start, t_end, t_index, t_cb;
        uint32_t t_zero;
        if (rd64(data, len, tls_off, &t_start) != 0 ||
            rd64(data, len, tls_off + 8, &t_end) != 0 ||
            rd64(data, len, tls_off + 16, &t_index) != 0 ||
            rd64(data, len, tls_off + 24, &t_cb) != 0 ||
            rd32(data, len, tls_off + 32, &t_zero) != 0) {
            return -3;
        }
        if (t_start < image_base || t_end < t_start ||
            t_end - image_base > (uint64_t)size_image ||
            t_index < image_base ||
            t_index - image_base + 4 > (uint64_t)size_image) {
            return -5;
        }
        uint32_t tpl_rva = (uint32_t)(t_start - image_base);
        uint32_t tpl_size = (uint32_t)(t_end - t_start);
        if ((uint64_t)tpl_size + (uint64_t)t_zero >
            (uint64_t)PE_TLS_TOTAL_MAX) {
            return -5;
        }
        if (tpl_size > 0) {
            uint32_t tpl_off;
            if (pe_rva_to_offset(out, data, len, tpl_rva,
                                 &tpl_off) != 0 ||
                (uint64_t)tpl_off + tpl_size > (uint64_t)len) {
                return -5;
            }
        }
        out->tls_present = 1;
        out->tls_template_rva = tpl_rva;
        out->tls_template_size = tpl_size;
        out->tls_zero_fill = t_zero;
        out->tls_index_rva = (uint32_t)(t_index - image_base);
        if (t_cb != 0) {
            if (t_cb < image_base ||
                t_cb - image_base >= (uint64_t)size_image) {
                return -5;
            }
            uint32_t cb_rva = (uint32_t)(t_cb - image_base);
            out->tls_callbacks_rva = cb_rva;
            for (int i = 0; i < PE_MAX_TLS_CALLBACKS; i++) {
                uint32_t cb_off;
                if (pe_rva_to_offset(out, data, len,
                                     cb_rva + (uint32_t)i * 8,
                                     &cb_off) != 0) {
                    return -5;
                }
                uint64_t cbva;
                if (rd64(data, len, cb_off, &cbva) != 0) {
                    return -3;
                }
                if (cbva == 0) {
                    break; /* 終端 */
                }
                if (cbva < image_base ||
                    cbva - image_base >= (uint64_t)size_image) {
                    return -5;
                }
                out->tls_callbacks[out->tls_callback_count] =
                    cbva - image_base;
                out->tls_callback_count++;
            }
            if (out->tls_callback_count == PE_MAX_TLS_CALLBACKS) {
                /* 上限に達した場合は、次の要素が終端 (0) で
                 * あることまで確かめる。続きがあるのに黙って
                 * 切り捨てることはしない。 */
                uint32_t cb_off;
                uint64_t cbva;
                if (pe_rva_to_offset(
                        out, data, len,
                        cb_rva +
                            (uint32_t)PE_MAX_TLS_CALLBACKS * 8,
                        &cb_off) != 0 ||
                    rd64(data, len, cb_off, &cbva) != 0 ||
                    cbva != 0) {
                    return -5;
                }
            }
        }
    }
    return 0;
}

uint32_t pe_tls_total_size(const pe_info *info) {
    if (info == NULL || !info->tls_present) {
        return 0;
    }
    return info->tls_template_size + info->tls_zero_fill;
}

int pe_tls_build_block(const pe_info *info, const uint8_t *data,
                       size_t len, uint8_t *block) {
    if (info == NULL || !info->tls_present || block == NULL) {
        return -1;
    }
    memset(block, 0, pe_tls_total_size(info));
    if (info->tls_template_size > 0) {
        uint32_t off;
        if (data == NULL ||
            pe_rva_to_offset(info, data, len,
                             info->tls_template_rva, &off) != 0 ||
            (uint64_t)off + info->tls_template_size >
                (uint64_t)len) {
            return -1;
        }
        memcpy(block, data + off, info->tls_template_size);
    }
    return 0;
}

/* ---- 対応する Win32 API (DLL ごと) ---- */

static const char *const PE_KERNEL32_APIS[] = {
    "ExitProcess",    "TerminateProcess", "GetStdHandle",
    "WriteFile",      "ReadFile",         "WriteConsoleA",
    "ReadConsoleA",   "CreateFileA",      "CloseHandle",
    "FlushFileBuffers", "GetCommandLineA", "GetProcessHeap",
    "HeapAlloc",      "HeapFree",         "VirtualAlloc",
    "VirtualFree",    "Sleep",            "GetTickCount",
    "HeapReAlloc",    "HeapSize",
    "GetTickCount64", "GetLastError",     "SetConsoleTitleA",
    "GetCurrentProcessId", "IsDebuggerPresent",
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
    "SetLastError",   "GetComputerNameA", "GetUserNameA",
    "GetSystemInfo",  "GetStartupInfoA",
    "GetCurrentThreadId",
    "GetThreadId",
    "WriteConsoleW",  "ReadConsoleW",
    "GetDiskFreeSpaceA",
    "lstrlenA",       "lstrcpyA",         "lstrcatA",
    "FormatMessageA",
    /* 段階 C2 の補完 (CRT の起動列が使うものと W 版の
     * 最小限)。実装は crt_dispatch 側にもある。 */
    "GetSystemTimeAsFileTime", "QueryPerformanceCounter",
    "QueryPerformanceFrequency", "GetFileType",
    "GetModuleHandleExA", "EncodePointer", "DecodePointer",
    "WideCharToMultiByte", "MultiByteToWideChar",
    "GetACP",         "GetOEMCP",         "GetCommandLineW",
    "GetEnvironmentVariableW", "GetModuleFileNameW",
    "GetCurrentDirectoryW", "CreateFileW",
    /* 実 MinGW バイナリの起動列が要求する分 (段階 C4 で
     * CriticalSection と TLS は実スレッド意味論へ格上げ。
     * pe.h に明記)。 */
    "DeleteCriticalSection", "EnterCriticalSection",
    "InitializeCriticalSection", "LeaveCriticalSection",
    "TryEnterCriticalSection",
    "IsDBCSLeadByteEx", "SetUnhandledExceptionFilter",
    "TlsAlloc",         "TlsFree",
    "TlsGetValue",      "TlsSetValue",
    "VirtualProtect",   "VirtualQuery",
    /* 段階 C3 の動的解決 (ホスト DLL に対してのみ)。 */
    "LoadLibraryA",   "LoadLibraryExA", "GetProcAddress",
    "FreeLibrary",
    /* 段階 C4 の協調スレッドと同期 (pe.h に意味論)。 */
    "CreateThread",   "ExitThread",     "GetExitCodeThread",
    "GetCurrentThread", "SuspendThread", "ResumeThread",
    "CreateEventA",   "SetEvent",       "ResetEvent",
    "CreateMutexA",   "ReleaseMutex",
    "WaitForSingleObject", "WaitForMultipleObjects",
    /* 段階 C5 の SEH (pe.h に意味論)。 */
    "RaiseException", "RtlCaptureContext",
    "RtlLookupFunctionEntry", "RtlVirtualUnwind",
    "RtlUnwindEx",
};

/* NTDLL.dll (段階 C5): Rtl 系だけを置く。 */
static const char *const PE_NTDLL_APIS[] = {
    "RtlCaptureContext", "RtlLookupFunctionEntry",
    "RtlVirtualUnwind",  "RtlUnwindEx",
};

/* USER32.dll: 窓とメッセージのコア (段階 3) + 子窓・
 * コントロール・MessageBox (段階 4) + メニュー (段階 5)
 * + カーソル (段階 6) + タイマー・クリップボード・
 * 窓配置・複数行 EDIT の土台 (段階 7) + スクロール
 * バー・ダイアログ補助・有効化・小物 (段階 8) +
 * ダイアログテンプレート (段階 9) + COMBOBOX と
 * ダイアログのキー処理・DefDlgProcA (段階 10)。 */
static const char *const PE_USER32_APIS[] = {
    "RegisterClassA",   "RegisterClassExA",
    "CreateWindowExA",  "CreateWindowA",
    "ShowWindow",       "DestroyWindow",
    "DefWindowProcA",   "GetMessageA",
    "PeekMessageA",     "TranslateMessage",
    "DispatchMessageA", "PostMessageA",
    "SendMessageA",     "PostQuitMessage",
    "InvalidateRect",   "UpdateWindow",
    "BeginPaint",       "EndPaint",
    "GetDC",            "ReleaseDC",
    "GetClientRect",    "GetWindowRect",
    "SetWindowTextA",   "GetWindowTextA",
    "IsWindow",         "GetSystemMetrics",
    "SetFocus",         "GetFocus",
    "FillRect",         "MessageBoxA",
    "CreateMenu",       "CreatePopupMenu",
    "AppendMenuA",      "SetMenu",
    "GetMenu",          "DestroyMenu",
    "DrawMenuBar",      "TrackPopupMenu",
    "LoadCursorA",      "SetCursor",
    "SetTimer",         "KillTimer",
    "MoveWindow",       "SetWindowPos",
    "OpenClipboard",    "CloseClipboard",
    "EmptyClipboard",   "SetClipboardData",
    "GetClipboardData", "IsClipboardFormatAvailable",
    "EnumClipboardFormats", "GetWindowLongA",
    "GetWindowContextHelpId", "SetWindowContextHelpId",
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
    "DefDlgProcA",
};

/* COMDLG32.dll: 共通ファイルダイアログ (段階 5、
 * 段階 11 で CommDlgExtendedError を追加)。 */
static const char *const PE_COMDLG32_APIS[] = {
    "GetOpenFileNameA", "GetSaveFileNameA",
    "CommDlgExtendedError",
};

/* GDI32.dll: 描画の最小コア (27H2 段階 3) +
 * フォント作成 (段階 6)。 */
static const char *const PE_GDI32_APIS[] = {
    "GetStockObject",   "CreateSolidBrush",
    "CreatePen",        "DeleteObject",
    "SelectObject",     "SetTextColor",
    "SetBkColor",       "TextOutA",
    "Rectangle",        "Ellipse",
    "MoveToEx",         "LineTo",
    "SetPixel",         "GetPixel",
    "CreateFontA",      "CreateFontIndirectA",
};

/* CRT 関数と api-ms 分類の対応 (段階 C2 で msvcrt
 * 実装、段階 C3 で分類化)。実装は pe_win32_dispatch
 * の手前の crt_dispatch が担う。表に無い関数は
 * インポート時点で失敗する。浮動小数点を返す関数
 * (strtod / atof / difftime 等) は、戻り値の xmm0 を
 * 返す経路がこの層に無いため入れていない (呼び出す
 * とインポート時点で可視に失敗する)。
 * cats は api-ms-win-crt-<分類>-l1-1-0.dll のどの
 * 分類から受けられるかを示す。0 の関数は msvcrt /
 * ucrtbase 経由でのみ受ける (実物の api-ms 分類に
 * 無い、あるいは分類が割れるもの)。 */
#define PE_CAT_RUNTIME 0x001u
#define PE_CAT_STDIO 0x002u
#define PE_CAT_HEAP 0x004u
#define PE_CAT_STRING 0x008u
#define PE_CAT_CONVERT 0x010u
#define PE_CAT_TIME 0x020u
#define PE_CAT_ENV 0x040u
#define PE_CAT_LOCALE 0x080u
#define PE_CAT_PRIVATE 0x100u
#define PE_CAT_FILESYSTEM 0x200u
#define PE_CAT_PROCESS 0x400u
#define PE_CAT_ALL 0x7FFu

typedef struct {
    const char *name;
    uint32_t cats;
} pe_crt_func;

static const pe_crt_func PE_CRT_FUNCS[] = {
    {"malloc", PE_CAT_HEAP}, {"calloc", PE_CAT_HEAP},
    {"realloc", PE_CAT_HEAP}, {"free", PE_CAT_HEAP},
    {"_msize", PE_CAT_HEAP},
    {"_set_new_mode", PE_CAT_HEAP}, /* 段階 C3 */
    {"memcpy", PE_CAT_PRIVATE}, {"memmove", PE_CAT_PRIVATE},
    {"memset", PE_CAT_PRIVATE}, {"memcmp", PE_CAT_PRIVATE},
    {"memchr", PE_CAT_PRIVATE},
    {"strlen", PE_CAT_STRING}, {"strcpy", PE_CAT_STRING},
    {"strncpy", PE_CAT_STRING}, {"strcat", PE_CAT_STRING},
    {"strncat", PE_CAT_STRING}, {"strcmp", PE_CAT_STRING},
    {"strncmp", PE_CAT_STRING}, {"strchr", PE_CAT_STRING},
    {"strrchr", PE_CAT_STRING}, {"strstr", PE_CAT_STRING},
    {"strspn", PE_CAT_STRING}, {"strcspn", PE_CAT_STRING},
    {"strpbrk", PE_CAT_STRING}, {"strtok", PE_CAT_STRING},
    {"_strdup", PE_CAT_STRING}, {"_stricmp", PE_CAT_STRING},
    {"_strnicmp", PE_CAT_STRING}, {"strnlen", PE_CAT_STRING},
    {"strdup", PE_CAT_STRING}, {"wcslen", PE_CAT_STRING},
    {"strerror", 0},
    {"printf", PE_CAT_STDIO}, {"fprintf", PE_CAT_STDIO},
    {"vprintf", PE_CAT_STDIO}, {"vfprintf", PE_CAT_STDIO},
    {"sprintf", PE_CAT_STDIO}, {"vsprintf", PE_CAT_STDIO},
    {"snprintf", PE_CAT_STDIO}, {"_snprintf", PE_CAT_STDIO},
    {"vsnprintf", PE_CAT_STDIO},
    {"_vsnprintf", PE_CAT_STDIO},
    {"puts", PE_CAT_STDIO}, {"putchar", PE_CAT_STDIO},
    {"fputs", PE_CAT_STDIO}, {"fputc", PE_CAT_STDIO},
    {"putc", PE_CAT_STDIO}, {"fgets", PE_CAT_STDIO},
    {"fgetc", PE_CAT_STDIO}, {"getc", PE_CAT_STDIO},
    {"getchar", PE_CAT_STDIO}, {"ungetc", PE_CAT_STDIO},
    {"fread", PE_CAT_STDIO}, {"fwrite", PE_CAT_STDIO},
    {"fopen", PE_CAT_STDIO}, {"fclose", PE_CAT_STDIO},
    {"fseek", PE_CAT_STDIO}, {"ftell", PE_CAT_STDIO},
    {"rewind", PE_CAT_STDIO}, {"fflush", PE_CAT_STDIO},
    {"feof", PE_CAT_STDIO}, {"ferror", PE_CAT_STDIO},
    {"clearerr", PE_CAT_STDIO}, {"setvbuf", PE_CAT_STDIO},
    {"perror", PE_CAT_STDIO},
    {"fgetpos", PE_CAT_STDIO}, {"fsetpos", PE_CAT_STDIO},
    {"_fileno", PE_CAT_STDIO},
    /* 段階 C3: UCRT の stdio 共通入口。 */
    {"__acrt_iob_func", PE_CAT_STDIO},
    {"__stdio_common_vfprintf", PE_CAT_STDIO},
    {"__stdio_common_vfwprintf", PE_CAT_STDIO},
    {"remove", PE_CAT_FILESYSTEM},
    {"rename", PE_CAT_FILESYSTEM},
    {"_get_osfhandle", PE_CAT_FILESYSTEM},
    {"_open", PE_CAT_FILESYSTEM},
    {"_close", PE_CAT_FILESYSTEM},
    {"_read", PE_CAT_FILESYSTEM},
    {"_write", PE_CAT_FILESYSTEM},
    {"_lseek", PE_CAT_FILESYSTEM},
    {"_isatty", PE_CAT_FILESYSTEM},
    {"__getmainargs", PE_CAT_RUNTIME},
    {"atexit", PE_CAT_RUNTIME}, {"exit", PE_CAT_RUNTIME},
    {"_exit", PE_CAT_RUNTIME}, {"_Exit", PE_CAT_RUNTIME},
    {"_cexit", PE_CAT_RUNTIME}, {"_c_exit", PE_CAT_RUNTIME},
    {"abort", PE_CAT_RUNTIME},
    {"_initterm", PE_CAT_RUNTIME},
    {"_initterm_e", PE_CAT_RUNTIME},
    {"__setusermatherr", PE_CAT_RUNTIME},
    /* 段階 C4: CRT のスレッド入口 (協調スレッドへ)。 */
    {"_beginthreadex", PE_CAT_RUNTIME},
    {"_beginthread", PE_CAT_RUNTIME},
    {"_endthreadex", PE_CAT_RUNTIME},
    {"_endthread", PE_CAT_RUNTIME},
    {"_errno", PE_CAT_RUNTIME},
    {"_set_errno", PE_CAT_RUNTIME},
    {"_get_errno", PE_CAT_RUNTIME},
    {"signal", PE_CAT_RUNTIME}, {"raise", PE_CAT_RUNTIME},
    /* 段階 C3: UCRT の起動列。 */
    {"__p___argc", PE_CAT_RUNTIME},
    {"__p___argv", PE_CAT_RUNTIME},
    {"__p___wargv", PE_CAT_RUNTIME},
    {"_configure_narrow_argv", PE_CAT_RUNTIME},
    {"_configure_wide_argv", PE_CAT_RUNTIME},
    {"_initialize_narrow_environment", PE_CAT_RUNTIME},
    {"_initialize_wide_environment", PE_CAT_RUNTIME},
    {"_crt_atexit", PE_CAT_RUNTIME},
    {"_crt_at_quick_exit", PE_CAT_RUNTIME},
    {"_set_invalid_parameter_handler", PE_CAT_RUNTIME},
    {"_fpreset", PE_CAT_RUNTIME},
    {"__p__fmode", PE_CAT_STDIO},
    {"__p__commode", PE_CAT_STDIO},
    {"__p__environ", PE_CAT_ENV},
    {"__p__wenviron", PE_CAT_ENV},
    {"time", PE_CAT_TIME}, {"_time64", PE_CAT_TIME},
    {"gmtime", PE_CAT_TIME}, {"_gmtime64", PE_CAT_TIME},
    {"localtime", PE_CAT_TIME},
    {"_localtime64", PE_CAT_TIME},
    {"mktime", PE_CAT_TIME}, {"_mktime64", PE_CAT_TIME},
    {"clock", PE_CAT_TIME}, {"strftime", PE_CAT_TIME},
    {"_tzset", PE_CAT_TIME}, /* 段階 C3 */
    {"atoi", PE_CAT_CONVERT}, {"atol", PE_CAT_CONVERT},
    {"atoll", PE_CAT_CONVERT}, {"strtol", PE_CAT_CONVERT},
    {"strtoul", PE_CAT_CONVERT},
    {"strtoll", PE_CAT_CONVERT},
    {"strtoull", PE_CAT_CONVERT},
    {"abs", PE_CAT_CONVERT}, {"labs", PE_CAT_CONVERT},
    {"llabs", PE_CAT_CONVERT}, {"div", PE_CAT_CONVERT},
    {"ldiv", PE_CAT_CONVERT},
    {"mbstowcs", PE_CAT_CONVERT},
    {"wcstombs", PE_CAT_CONVERT},
    {"mbtowc", PE_CAT_CONVERT}, {"wctomb", PE_CAT_CONVERT},
    {"getenv", PE_CAT_ENV}, {"_putenv", PE_CAT_ENV},
    {"setlocale", PE_CAT_LOCALE},
    {"localeconv", PE_CAT_LOCALE},
    {"___lc_codepage_func", PE_CAT_LOCALE},
    {"___mb_cur_max_func", PE_CAT_LOCALE},
    {"_getpid", PE_CAT_PROCESS},
    /* 実 MinGW バイナリの起動列が要求する分。 */
    {"__C_specific_handler", PE_CAT_PRIVATE},
    {"__iob_func", PE_CAT_STDIO},
    {"__set_app_type", 0}, {"_set_app_type", PE_CAT_RUNTIME},
    {"_amsg_exit", 0},
    {"_lock", 0}, {"_unlock", 0}, {"_onexit", 0},
};

/* VCRUNTIME140.dll: 非例外部分のみ (段階 C3)。
 * __security_cookie はデータ (PE_CRT_DATA 側)。 */
static const char *const PE_VCRUNTIME_APIS[] = {
    "memcpy",        "memmove",       "memset",
    "memcmp",        "memchr",
    "strlen",        "strchr",        "strrchr",
    "strstr",
    "__C_specific_handler", "__security_check_cookie",
};

/* CRT のデータインポート (段階 C2、段階 C3 で分類
 * 化)。CRT データページ内のオフセットと対にする。
 * cats の意味は PE_CRT_FUNCS と同じ。 */
typedef struct {
    const char *name;
    uint32_t off;
    uint32_t cats;
} pe_data_sym;

static const pe_data_sym PE_CRT_DATA[] = {
    {"_fmode", PE_CRT_OFF_FMODE, PE_CAT_STDIO},
    {"_commode", PE_CRT_OFF_COMMODE, PE_CAT_STDIO},
    {"__mb_cur_max", PE_CRT_OFF_MBCURMAX, PE_CAT_LOCALE},
    {"_environ", PE_CRT_OFF_ENVIRON, PE_CAT_ENV},
    {"__initenv", PE_CRT_OFF_INITENV, 0},
    {"_pgmptr", PE_CRT_OFF_PGMPTR, 0},
    {"_iob", PE_CRT_OFF_IOB, 0},
    /* 段階 C3: UCRT の時刻系データ。 */
    {"__daylight", PE_CRT_OFF_DAYLIGHT, PE_CAT_TIME},
    {"__timezone", PE_CRT_OFF_TIMEZONE, PE_CAT_TIME},
    {"__tzname", PE_CRT_OFF_TZNAME, PE_CAT_TIME},
};

static const pe_data_sym *crt_data_sym(const char *func) {
    for (size_t i = 0;
         i < sizeof(PE_CRT_DATA) / sizeof(PE_CRT_DATA[0]);
         i++) {
        if (strcmp(func, PE_CRT_DATA[i].name) == 0) {
            return &PE_CRT_DATA[i];
        }
    }
    return NULL;
}

/* VCRUNTIME140 のデータインポート (段階 C3)。 */
static const pe_data_sym PE_VCRUNTIME_DATA[] = {
    {"__security_cookie", PE_CRT_OFF_SECCOOKIE, 0},
};

static const pe_data_sym *vcruntime_data_sym(
    const char *func) {
    for (size_t i = 0;
         i < sizeof(PE_VCRUNTIME_DATA) /
               sizeof(PE_VCRUNTIME_DATA[0]);
         i++) {
        if (strcmp(func, PE_VCRUNTIME_DATA[i].name) == 0) {
            return &PE_VCRUNTIME_DATA[i];
        }
    }
    return NULL;
}

/* DLL 名の照合 (大文字小文字を区別しない)。 */
static int dll_name_is(const char *dll, const char *want_upper) {
    size_t i = 0;
    while (want_upper[i] != '\0') {
        char c = dll[i];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        if (c != want_upper[i]) {
            return 0;
        }
        i++;
    }
    return dll[i] == '\0';
}

static int name_in(const char *const *table, size_t n,
                   const char *func) {
    for (size_t k = 0; k < n; k++) {
        if (strcmp(func, table[k]) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ---- DLL の振り分け (段階 C3 のフォワーディング) ----
 * ホスト実装済み DLL を種類に写す。api-ms-win-crt-*
 * は分類ビットを返す。未知の DLL 名は PE_DLL_NONE
 * (= インポート時点で可視に失敗)。 */
enum {
    PE_DLL_NONE = 0,
    PE_DLL_KERNEL32,
    PE_DLL_USER32,
    PE_DLL_GDI32,
    PE_DLL_COMDLG32,
    PE_DLL_CRT_ALL, /* msvcrt.dll: 全分類 */
    PE_DLL_CRT_CAT, /* api-ms-win-crt-<分類>-l1-1-0.dll */
    PE_DLL_VCRUNTIME,
    PE_DLL_UCRTBASE, /* ucrtbase.dll: 全分類 */
    PE_DLL_NTDLL,    /* ntdll.dll: Rtl 系のみ (段階 C5) */
};

/* api-ms の分類名 → カテゴリビット。 */
static uint32_t pe_api_ms_cat(const char *dll) {
    /* 大文字化した DLL 名が "API-MS-WIN-CRT-" で始まり
     * "-L1-1-0.DLL" で終わる形かを見て、中間の分類名
     * を切り出す。 */
    char up[PE_DLL_NAME_LEN];
    size_t n = 0;
    while (dll[n] != '\0' && n < sizeof(up) - 1) {
        char c = dll[n];
        if (c >= 'a' && c <= 'z') {
            c = (char)(c - 'a' + 'A');
        }
        up[n++] = c;
    }
    up[n] = '\0';
    static const char pre[] = "API-MS-WIN-CRT-";
    static const char suf[] = "-L1-1-0.DLL";
    size_t pl = sizeof(pre) - 1, sl = sizeof(suf) - 1;
    if (n <= pl + sl || strncmp(up, pre, pl) != 0 ||
        strcmp(up + n - sl, suf) != 0) {
        return 0;
    }
    char cat[24];
    size_t cl = n - pl - sl;
    if (cl >= sizeof(cat)) {
        return 0;
    }
    memcpy(cat, up + pl, cl);
    cat[cl] = '\0';
    static const struct {
        const char *name;
        uint32_t bit;
    } cats[] = {
        {"RUNTIME", PE_CAT_RUNTIME}, {"STDIO", PE_CAT_STDIO},
        {"HEAP", PE_CAT_HEAP},       {"STRING", PE_CAT_STRING},
        {"CONVERT", PE_CAT_CONVERT}, {"TIME", PE_CAT_TIME},
        {"ENVIRONMENT", PE_CAT_ENV}, {"LOCALE", PE_CAT_LOCALE},
        {"PRIVATE", PE_CAT_PRIVATE},
        {"FILESYSTEM", PE_CAT_FILESYSTEM},
        {"PROCESS", PE_CAT_PROCESS},
    };
    for (size_t i = 0; i < sizeof(cats) / sizeof(cats[0]);
         i++) {
        if (strcmp(cat, cats[i].name) == 0) {
            return cats[i].bit;
        }
    }
    return 0;
}

/* DLL 名 → 種類。CRT_CAT のときは *cat_out に分類
 * ビットを返す。 */
static int pe_dll_kind(const char *dll, uint32_t *cat_out) {
    if (cat_out != NULL) {
        *cat_out = 0;
    }
    if (dll_name_is(dll, "KERNEL32.DLL")) {
        return PE_DLL_KERNEL32;
    }
    if (dll_name_is(dll, "USER32.DLL")) {
        return PE_DLL_USER32;
    }
    if (dll_name_is(dll, "GDI32.DLL")) {
        return PE_DLL_GDI32;
    }
    if (dll_name_is(dll, "COMDLG32.DLL")) {
        return PE_DLL_COMDLG32;
    }
    if (dll_name_is(dll, "MSVCRT.DLL")) {
        return PE_DLL_CRT_ALL;
    }
    if (dll_name_is(dll, "UCRTBASE.DLL")) {
        return PE_DLL_UCRTBASE;
    }
    if (dll_name_is(dll, "VCRUNTIME140.DLL")) {
        return PE_DLL_VCRUNTIME;
    }
    if (dll_name_is(dll, "NTDLL.DLL")) {
        return PE_DLL_NTDLL;
    }
    uint32_t cat = pe_api_ms_cat(dll);
    if (cat != 0) {
        if (cat_out != NULL) {
            *cat_out = cat;
        }
        return PE_DLL_CRT_CAT;
    }
    return PE_DLL_NONE;
}

/* CRT 関数が要求カテゴリ (ビット 1 つ) で受けられるか。
 * cat == PE_CAT_ALL なら表にあることだけを見る。 */
static int crt_func_ok(const char *func, uint32_t cat) {
    for (size_t i = 0;
         i < sizeof(PE_CRT_FUNCS) / sizeof(PE_CRT_FUNCS[0]);
         i++) {
        if (strcmp(func, PE_CRT_FUNCS[i].name) == 0) {
            return cat == PE_CAT_ALL ||
                   (PE_CRT_FUNCS[i].cats & cat) != 0;
        }
    }
    return 0;
}

static int crt_data_ok(const char *func, uint32_t cat) {
    const pe_data_sym *s = crt_data_sym(func);
    if (s == NULL) {
        return 0;
    }
    return cat == PE_CAT_ALL || (s->cats & cat) != 0;
}

int pe_import_dll_is_host(const char *dll) {
    uint32_t cat = 0;
    return pe_dll_kind(dll, &cat) != PE_DLL_NONE;
}

int pe_import_supported(const pe_import *imp) {
    if (imp == NULL || imp->by_ordinal) {
        return 0;
    }
    uint32_t cat = 0;
    switch (pe_dll_kind(imp->dll, &cat)) {
    case PE_DLL_KERNEL32:
        return name_in(PE_KERNEL32_APIS,
                       sizeof(PE_KERNEL32_APIS) /
                           sizeof(PE_KERNEL32_APIS[0]),
                       imp->func);
    case PE_DLL_USER32:
        return name_in(PE_USER32_APIS,
                       sizeof(PE_USER32_APIS) /
                           sizeof(PE_USER32_APIS[0]),
                       imp->func);
    case PE_DLL_GDI32:
        return name_in(PE_GDI32_APIS,
                       sizeof(PE_GDI32_APIS) /
                           sizeof(PE_GDI32_APIS[0]),
                       imp->func);
    case PE_DLL_COMDLG32:
        return name_in(PE_COMDLG32_APIS,
                       sizeof(PE_COMDLG32_APIS) /
                           sizeof(PE_COMDLG32_APIS[0]),
                       imp->func);
    case PE_DLL_CRT_ALL:
    case PE_DLL_UCRTBASE:
        return crt_func_ok(imp->func, PE_CAT_ALL) ||
               crt_data_ok(imp->func, PE_CAT_ALL);
    case PE_DLL_CRT_CAT:
        return crt_func_ok(imp->func, cat) ||
               crt_data_ok(imp->func, cat);
    case PE_DLL_VCRUNTIME:
        return name_in(PE_VCRUNTIME_APIS,
                       sizeof(PE_VCRUNTIME_APIS) /
                           sizeof(PE_VCRUNTIME_APIS[0]),
                       imp->func) ||
               vcruntime_data_sym(imp->func) != NULL;
    case PE_DLL_NTDLL:
        return name_in(PE_NTDLL_APIS,
                       sizeof(PE_NTDLL_APIS) /
                           sizeof(PE_NTDLL_APIS[0]),
                       imp->func);
    default:
        return 0;
    }
}

/* ---- エクスポート解決 (段階 C5) ----
 * エクスポートディレクトリを引く。名前表はソート
 * 済みのはずだが、壊れた表でも安全なよう線形に探す
 * (件数は上限で切る)。フォワーダ (関数 RVA が
 * エクスポートディレクトリ自身を指す) は解決せず
 * -2 で可視に失敗させる。 */
#define PE_EXPORT_MAX_FUNCS 8192
#define PE_EXPORT_MAX_NAMES 8192

int pe_export_find(const pe_info *info, const uint8_t *data,
                   size_t len, const char *name,
                   uint32_t ordinal, uint32_t *rva_out) {
    if (info == NULL || data == NULL || rva_out == NULL ||
        info->export_rva == 0) {
        return -1;
    }
    uint32_t dir_off;
    if (pe_rva_to_offset(info, data, len, info->export_rva,
                         &dir_off) != 0) {
        return -1;
    }
    uint32_t ord_base, nfunc, nname, aof, aon, aono;
    if (rd32(data, len, dir_off + 16, &ord_base) != 0 ||
        rd32(data, len, dir_off + 20, &nfunc) != 0 ||
        rd32(data, len, dir_off + 24, &nname) != 0 ||
        rd32(data, len, dir_off + 28, &aof) != 0 ||
        rd32(data, len, dir_off + 32, &aon) != 0 ||
        rd32(data, len, dir_off + 36, &aono) != 0) {
        return -1;
    }
    if (nfunc == 0 || nfunc > PE_EXPORT_MAX_FUNCS ||
        nname > PE_EXPORT_MAX_NAMES) {
        return -1;
    }
    uint32_t idx;
    if (name == NULL) {
        if (ordinal < ord_base) {
            return -1;
        }
        idx = ordinal - ord_base;
        if (idx >= nfunc) {
            return -1;
        }
    } else {
        idx = 0xFFFFFFFFu;
        for (uint32_t i = 0; i < nname; i++) {
            uint32_t name_rva;
            {
                uint32_t ent_off;
                if (pe_rva_to_offset(info, data, len,
                                     aon + i * 4,
                                     &ent_off) != 0 ||
                    rd32(data, len, ent_off, &name_rva) != 0) {
                    return -1;
                }
            }
            char ename[PE_IMPORT_NAME_LEN];
            if (copy_cstr(info, data, len, name_rva, ename,
                          sizeof(ename)) != 0) {
                return -1;
            }
            if (strcmp(ename, name) == 0) {
                uint32_t o_off;
                uint16_t oi;
                if (pe_rva_to_offset(info, data, len,
                                     aono + i * 2,
                                     &o_off) != 0 ||
                    rd16(data, len, o_off, &oi) != 0) {
                    return -1;
                }
                if (oi >= nfunc) {
                    return -1;
                }
                idx = oi;
                break;
            }
        }
        if (idx == 0xFFFFFFFFu) {
            return -1;
        }
    }
    uint32_t f_off, frva;
    if (pe_rva_to_offset(info, data, len, aof + idx * 4,
                         &f_off) != 0 ||
        rd32(data, len, f_off, &frva) != 0) {
        return -1;
    }
    if (frva == 0) {
        return -1; /* 歯抜けの序数は実在しない */
    }
    if (frva >= info->export_rva &&
        frva < info->export_rva + info->export_size) {
        return -2; /* フォワーダ */
    }
    if (frva >= info->size_of_image) {
        return -1;
    }
    *rva_out = frva;
    return 0;
}

/* ---- モジュール登録簿 (段階 C5) ----
 * EXE と読み込んだ DLL を並べる。登録簿は pe.c の
 * 静的領域に置く (pe_info と同じ理由: 大きいので
 * カーネルスタックに載せない)。 */
static pe_module g_modules[PE_MAX_MODULES];
static int g_module_count;
static int g_next_tls_slot; /* 0 = EXE 予約済み */

/* 大文字小文字を無視した名前比較。 */
static int mod_name_eq(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        char ca = *a, cb = *b;
        if (ca >= 'a' && ca <= 'z') {
            ca = (char)(ca - 'a' + 'A');
        }
        if (cb >= 'a' && cb <= 'z') {
            cb = (char)(cb - 'a' + 'A');
        }
        if (ca != cb) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

/* DLL のホストインポート用ディスパッチ表。名前は
 * ここへ複写して保持する (ランナーの一時 pe_info は
 * 実行中に消えるため)。 */
typedef struct {
    int used;
    char dll[PE_DLL_NAME_LEN];
    char func[PE_IMPORT_NAME_LEN];
} pe_dllimp_ent;
static pe_dllimp_ent g_dllimp[PE_DLL_STUBS];
static int g_dllimp_count;

int pe_dll_name_ok(const char *name) {
    if (name == NULL || name[0] == '\0') {
        return -1;
    }
    size_t n = 0;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/' || *p == '\\' || *p == ':') {
            return -1; /* パス形式は丸ごと拒否する */
        }
        n++;
        if (n >= PE_DLL_NAME_LEN) {
            return -1;
        }
    }
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        return -1;
    }
    for (size_t i = 0; i + 1 < n; i++) {
        if (name[i] == '.' && name[i + 1] == '.') {
            return -1; /* 遡り片を含む名前も拒否 */
        }
    }
    return 0;
}

void pe_modules_reset(void) {
    for (int i = 0; i < PE_MAX_MODULES; i++) {
        g_modules[i].used = 0;
    }
    g_module_count = 0;
    g_next_tls_slot = 1;
    for (int i = 0; i < PE_DLL_STUBS; i++) {
        g_dllimp[i].used = 0;
    }
    g_dllimp_count = 0;
}

static int module_add_common(const char *name, uint64_t base,
                             const uint8_t *data, size_t len,
                             const pe_module_desc *desc,
                             int is_exe, int *tls_slot_out) {
    if (name == NULL || data == NULL || desc == NULL ||
        base == 0 || g_module_count >= PE_MAX_MODULES) {
        return -1;
    }
    /* ファイル名部分だけを保持する。 */
    const char *base_name = name;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/') {
            base_name = p + 1;
        }
    }
    if (base_name[0] == '\0' ||
        strlen(base_name) >= PE_DLL_NAME_LEN) {
        return -1;
    }
    pe_module *m = &g_modules[g_module_count];
    memset(m, 0, sizeof(*m));
    m->used = 1;
    m->is_exe = is_exe;
    strcpy(m->name, base_name);
    m->base = base;
    m->size = desc->size_of_image;
    m->data = data;
    m->len = len;
    m->desc = *desc;
    m->refcount = 1;
    m->detached = 0;
    m->tls_slot = -1;
    if (desc->tls_present) {
        m->tls_slot = is_exe ? 0 : g_next_tls_slot++;
    }
    if (tls_slot_out != NULL) {
        *tls_slot_out = m->tls_slot;
    }
    g_module_count++;
    return g_module_count - 1;
}

int pe_module_add_exe(const char *name, uint64_t base,
                      const uint8_t *data, size_t len,
                      const pe_module_desc *desc) {
    return module_add_common(name, base, data, len, desc, 1,
                             NULL);
}

int pe_module_add_dll(const char *name, uint64_t base,
                      const uint8_t *data, size_t len,
                      const pe_module_desc *desc,
                      int *tls_slot_out) {
    return module_add_common(name, base, data, len, desc, 0,
                             tls_slot_out);
}

int pe_module_count(void) { return g_module_count; }

const pe_module *pe_module_at(int idx) {
    if (idx < 0 || idx >= g_module_count) {
        return NULL;
    }
    return &g_modules[idx];
}

const pe_module *pe_module_by_base(uint64_t base) {
    for (int i = 0; i < g_module_count; i++) {
        if (g_modules[i].used && g_modules[i].base == base) {
            return &g_modules[i];
        }
    }
    return NULL;
}

const pe_module *pe_module_by_name(const char *name) {
    if (name == NULL) {
        return NULL;
    }
    const char *base_name = name;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '/') {
            base_name = p + 1;
        }
    }
    for (int i = 0; i < g_module_count; i++) {
        if (g_modules[i].used &&
            mod_name_eq(g_modules[i].name, base_name)) {
            return &g_modules[i];
        }
    }
    return NULL;
}

int pe_module_export_va(int idx, const char *name,
                        uint32_t ordinal, uint64_t *va_out) {
    if (idx < 0 || idx >= g_module_count || va_out == NULL) {
        return -1;
    }
    const pe_module *m = &g_modules[idx];
    if (!m->used || m->detached) {
        return -1;
    }
    /* pe_export_find は pe_info を要求するので、
     * 記述子から最小の pe_info を組み立てる。セクション
     * 情報は要らない (エクスポート RVA はそのまま
     * ファイルオフセット近似では解釈できないため、
     * pe_rva_to_offset 用にセクションが要る)。ここでは
     * 登録時にランナーが渡した記述子ではなく、
     * モジュール自身のバイト列を軽く解析し直す。 */
    /* pe_info は ~150 KB あるのでスタックに置けない
     * (ディスパッチ文脈のカーネルスタックを突き抜けて
     * .bss を踏む — 段階 C5 で実測)。静的領域に置く。
     * この経路は再入しない (GetProcAddress の処理中
     * にエクスポート解決が入れ子になることはない)。 */
    static pe_info li;
    if (pe_parse(m->data, m->len, &li) != 0) {
        return -1;
    }
    uint32_t rva;
    int r = pe_export_find(&li, m->data, m->len, name,
                           ordinal, &rva);
    if (r != 0) {
        return r;
    }
    *va_out = m->base + rva;
    return 0;
}

int pe_host_import_intern(const char *dll, const char *func) {
    if (dll == NULL || func == NULL ||
        strlen(dll) >= PE_DLL_NAME_LEN ||
        strlen(func) >= PE_IMPORT_NAME_LEN) {
        return -1;
    }
    for (int i = 0; i < g_dllimp_count; i++) {
        if (g_dllimp[i].used &&
            mod_name_eq(g_dllimp[i].dll, dll) &&
            strcmp(g_dllimp[i].func, func) == 0) {
            return i;
        }
    }
    if (g_dllimp_count >= PE_DLL_STUBS) {
        return -1;
    }
    int i = g_dllimp_count++;
    g_dllimp[i].used = 1;
    strcpy(g_dllimp[i].dll, dll);
    strcpy(g_dllimp[i].func, func);
    return i;
}

/* ---- 動的解決 (段階 C3: LoadLibrary / GetProcAddress) ----
 * ホスト DLL は常駐なので、ハンドルは「種類と分類
 * から決まる擬似ハンドル」。実ファイルの DLL は
 * 段階 C5 まで存在しないため、対象外の名前は NULL +
 * エラー 126 で可視に失敗する。
 * GetProcAddress が返す関数アドレスは、ランナーが
 * 用意する動的スタブページ (pe_io.dyn_stub_va) の
 * 16 バイトスロット。ディスパッチ番号は
 * 0x1000 + PE_MAX_IMPORTS + 添字で、インポート
 * スタブと衝突しない。 */

#define PE_DYN_MAX PE_DYN_STUBS

/* 前方宣言 (実体は後方)。 */
static pe_io g_pe_io;
static int g_dyn_count;
static int od_guest_write(uint64_t va, const void *src,
                          size_t n);

typedef struct {
    const char *func; /* 対応表内の文字列へのポインタ */
    int kind;
    uint32_t cat;
} pe_dyn_ent;

static pe_dyn_ent g_dyn[PE_DYN_MAX];
/* g_dyn_count は CRT 状態の節で宣言し、リセットする。 */

static uint64_t hostmod_handle(int kind, uint32_t cat) {
    return 0xC3000000ULL + ((uint64_t)(uint32_t)kind << 20) +
           cat;
}

static int hostmod_from_handle(uint64_t h, int *kind_out,
                               uint32_t *cat_out) {
    if (h < 0xC3000000ULL ||
        h >= 0xC3000000ULL + (16ULL << 20) + 0x100000ULL) {
        return 0;
    }
    uint64_t v = h - 0xC3000000ULL;
    int kind = (int)(v >> 20);
    uint32_t cat = (uint32_t)(v & 0xFFFFFULL);
    if (kind <= PE_DLL_NONE || kind > PE_DLL_UCRTBASE) {
        return 0;
    }
    if (kind == PE_DLL_CRT_CAT) {
        /* 分類は単一ビットでなければならない。 */
        if (cat == 0 || (cat & (cat - 1)) != 0 ||
            cat > PE_CAT_PROCESS) {
            return 0;
        }
    } else if (cat != 0) {
        return 0;
    }
    *kind_out = kind;
    *cat_out = cat;
    return 1;
}

/* DLL の種類 → 正規名 (GetModuleFileNameA 用)。 */
static const char *hostmod_canon_name(int kind, uint32_t cat,
                                      char *buf, size_t bufsz) {
    switch (kind) {
    case PE_DLL_KERNEL32:
        return "KERNEL32.dll";
    case PE_DLL_USER32:
        return "USER32.dll";
    case PE_DLL_GDI32:
        return "GDI32.dll";
    case PE_DLL_COMDLG32:
        return "COMDLG32.dll";
    case PE_DLL_CRT_ALL:
        return "msvcrt.dll";
    case PE_DLL_UCRTBASE:
        return "ucrtbase.dll";
    case PE_DLL_VCRUNTIME:
        return "VCRUNTIME140.dll";
    case PE_DLL_NTDLL:
        return "NTDLL.dll";
    case PE_DLL_CRT_CAT: {
        static const struct {
            uint32_t bit;
            const char *name;
        } cats[] = {
            {PE_CAT_RUNTIME, "runtime"}, {PE_CAT_STDIO, "stdio"},
            {PE_CAT_HEAP, "heap"},       {PE_CAT_STRING, "string"},
            {PE_CAT_CONVERT, "convert"}, {PE_CAT_TIME, "time"},
            {PE_CAT_ENV, "environment"}, {PE_CAT_LOCALE, "locale"},
            {PE_CAT_PRIVATE, "private"},
            {PE_CAT_FILESYSTEM, "filesystem"},
            {PE_CAT_PROCESS, "process"},
        };
        for (size_t i = 0; i < sizeof(cats) / sizeof(cats[0]);
             i++) {
            if (cats[i].bit == cat) {
                static const char pre[] = "api-ms-win-crt-";
                static const char suf[] = "-l1-1-0.dll";
                size_t pl = sizeof(pre) - 1;
                size_t nl = strlen(cats[i].name);
                size_t sl = sizeof(suf) - 1;
                if (pl + nl + sl + 1 > bufsz) {
                    return NULL;
                }
                memcpy(buf, pre, pl);
                memcpy(buf + pl, cats[i].name, nl);
                memcpy(buf + pl + nl, suf, sl + 1);
                return buf;
            }
        }
        return NULL;
    }
    default:
        return NULL;
    }
}

/* LoadLibrary 系の名前解決: パス部分を落とし、
 * ".dll" の省略を補ってから種類へ写す。対象外は
 * PE_DLL_NONE。 */
static int hostmod_lookup(const char *name, uint32_t *cat_out) {
    const char *base = name;
    for (const char *p = name; *p != '\0'; p++) {
        if (*p == '\\' || *p == '/') {
            base = p + 1;
        }
    }
    char buf[PE_DLL_NAME_LEN];
    size_t n = strlen(base);
    if (n == 0 || n >= sizeof(buf)) {
        return PE_DLL_NONE;
    }
    memcpy(buf, base, n + 1);
    int has_dll = 0;
    if (n > 4) {
        const char *tail = buf + n - 4;
        has_dll = (tail[0] == '.' &&
                   (tail[1] == 'd' || tail[1] == 'D') &&
                   (tail[2] == 'l' || tail[2] == 'L') &&
                   (tail[3] == 'l' || tail[3] == 'L'));
    }
    if (!has_dll) {
        if (n + 4 >= sizeof(buf)) {
            return PE_DLL_NONE;
        }
        memcpy(buf + n, ".dll", 5);
    }
    return pe_dll_kind(buf, cat_out);
}

/* 関数名 → 対応表内の文字列ポインタ (動的表に実
 * ポインタを保持するため)。無い場合は NULL。 */
static const char *table_func_ptr(const char *const *tab,
                                  size_t count,
                                  const char *func) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(tab[i], func) == 0) {
            return tab[i];
        }
    }
    return NULL;
}

static const char *hostmod_func_ptr(int kind, uint32_t cat,
                                    const char *func) {
    switch (kind) {
    case PE_DLL_KERNEL32:
        return table_func_ptr(PE_KERNEL32_APIS,
                              sizeof(PE_KERNEL32_APIS) /
                                  sizeof(PE_KERNEL32_APIS[0]),
                              func);
    case PE_DLL_USER32:
        return table_func_ptr(PE_USER32_APIS,
                              sizeof(PE_USER32_APIS) /
                                  sizeof(PE_USER32_APIS[0]),
                              func);
    case PE_DLL_GDI32:
        return table_func_ptr(PE_GDI32_APIS,
                              sizeof(PE_GDI32_APIS) /
                                  sizeof(PE_GDI32_APIS[0]),
                              func);
    case PE_DLL_COMDLG32:
        return table_func_ptr(PE_COMDLG32_APIS,
                              sizeof(PE_COMDLG32_APIS) /
                                  sizeof(PE_COMDLG32_APIS[0]),
                              func);
    case PE_DLL_VCRUNTIME:
        return table_func_ptr(PE_VCRUNTIME_APIS,
                              sizeof(PE_VCRUNTIME_APIS) /
                                  sizeof(PE_VCRUNTIME_APIS[0]),
                              func);
    case PE_DLL_NTDLL:
        return table_func_ptr(PE_NTDLL_APIS,
                              sizeof(PE_NTDLL_APIS) /
                                  sizeof(PE_NTDLL_APIS[0]),
                              func);
    case PE_DLL_CRT_ALL:
    case PE_DLL_UCRTBASE:
    case PE_DLL_CRT_CAT: {
        uint32_t want = (kind == PE_DLL_CRT_CAT) ? cat
                                                 : PE_CAT_ALL;
        for (size_t i = 0;
             i < sizeof(PE_CRT_FUNCS) / sizeof(PE_CRT_FUNCS[0]);
             i++) {
            if (strcmp(PE_CRT_FUNCS[i].name, func) == 0 &&
                (want == PE_CAT_ALL ||
                 (PE_CRT_FUNCS[i].cats & want) != 0)) {
                return PE_CRT_FUNCS[i].name;
            }
        }
        return NULL;
    }
    default:
        return NULL;
    }
}

/* (種類, 分類, 関数) の動的スロットを引く。無ければ
 * 動的スタブページへ新規に割り当てる。失敗は -1。 */
static int dyn_intern(int kind, uint32_t cat,
                      const char *func) {
    for (int i = 0; i < g_dyn_count; i++) {
        if (g_dyn[i].kind == kind && g_dyn[i].cat == cat &&
            g_dyn[i].func == func) {
            return i;
        }
    }
    if (g_dyn_count >= PE_DYN_MAX ||
        g_pe_io.dyn_stub_va == 0) {
        return -1;
    }
    int idx = g_dyn_count;
    uint64_t slot = g_pe_io.dyn_stub_va + (uint64_t)idx * 16;
    uint32_t num = 0x1000 + PE_MAX_IMPORTS + (uint32_t)idx;
    uint8_t code[16];
    memset(code, 0x90, sizeof(code));
    code[0] = 0xB8; /* mov eax, num */
    code[1] = (uint8_t)(num & 0xFF);
    code[2] = (uint8_t)((num >> 8) & 0xFF);
    code[3] = (uint8_t)((num >> 16) & 0xFF);
    code[4] = (uint8_t)((num >> 24) & 0xFF);
    code[5] = 0xCD; /* int 0x80 */
    code[6] = 0x80;
    code[7] = 0xC3; /* ret */
    if (od_guest_write(slot, code, sizeof(code)) != 0) {
        return -1;
    }
    g_dyn[idx].func = func;
    g_dyn[idx].kind = kind;
    g_dyn[idx].cat = cat;
    g_dyn_count++;
    return idx;
}

/* ---- Win32 呼び出しの実装 ---- */

static const pe_info *g_pe;
static pe_io g_pe_io;
static compat_image *g_pe_img;
static uint32_t g_last_error;

/* ---- ゲストヒープ (互換トラック段階 C1 で実化) ----
 * イメージ直後の brk 領域 (PE_HEAP_SIZE) を使うフリー
 * リスト方式のアロケータ。ブロックは 16 バイトのヘッダ
 * + 本体で、ヘッダは [全体サイズ (16 の倍数、bit0 = 使用中),
 * 次の空きブロックへのポインタ (空きのとき)]。空きリストは
 * アドレス順に保ち、解放時に物理的に隣接する空きブロック
 * と併合する。空きが無ければ未使用の末尾 (フロンティア)
 * から切り出す。ブロックは最小 32 バイト、16 バイト境界。 */
static uint64_t g_heap_base;
static uint64_t g_heap_limit;
static uint64_t g_heap_frontier; /* 未切り出し領域の先頭 */
static uint64_t g_heap_free;     /* 空きリストの先頭 (0 = 無し) */

#define PE_HEAP_HDR 16

static uint64_t heap_blk_size(uint64_t blk) {
    return *(const uint64_t *)(uintptr_t)blk & ~1ULL;
}

static int heap_blk_used(uint64_t blk) {
    return (int)(*(const uint64_t *)(uintptr_t)blk & 1ULL);
}

static uint64_t heap_blk_next(uint64_t blk) {
    return *(const uint64_t *)(uintptr_t)(blk + 8);
}

static void heap_blk_set(uint64_t blk, uint64_t size, int used,
                         uint64_t next) {
    *(uint64_t *)(uintptr_t)blk = size | (used ? 1ULL : 0ULL);
    *(uint64_t *)(uintptr_t)(blk + 8) = next;
}

/* blk が本物のブロック境界かどうかを、物理チェーンを
 * 先頭から歩いて確かめる (解放・再確保・サイズ取得の
 * 検証用。ゲストがでたらめなポインタを渡しても、ヒープ
 * の帳簿を壊さないため)。 */
static int heap_blk_valid(uint64_t blk) {
    if (g_heap_base == 0 || blk < g_heap_base ||
        blk >= g_heap_frontier || ((blk - g_heap_base) & 15) != 0) {
        return 0;
    }
    uint64_t walk = g_heap_base;
    while (walk < blk) {
        uint64_t wsz = heap_blk_size(walk);
        if (wsz < 32 || (wsz & 15) != 0 ||
            walk + wsz > g_heap_frontier) {
            return 0;
        }
        walk += wsz;
    }
    return walk == blk;
}

/* 空きブロック (サイズはヘッダに設定済み) をアドレス順の
 * 空きリストへ入れ、物理的に隣接する空きと併合する。 */
static void heap_insert_free(uint64_t blk) {
    uint64_t sz = heap_blk_size(blk);
    uint64_t prev = 0;
    uint64_t cur = g_heap_free;
    while (cur != 0 && cur < blk) {
        prev = cur;
        cur = heap_blk_next(cur);
    }
    uint64_t after = cur;
    if (cur != 0 && blk + sz == cur) {
        sz += heap_blk_size(cur);
        after = heap_blk_next(cur);
    }
    if (prev != 0 && prev + heap_blk_size(prev) == blk) {
        heap_blk_set(prev, heap_blk_size(prev) + sz, 0, after);
        return;
    }
    heap_blk_set(blk, sz, 0, after);
    if (prev != 0) {
        *(uint64_t *)(uintptr_t)(prev + 8) = blk;
    } else {
        g_heap_free = blk;
    }
}

static uint64_t heap_alloc(uint64_t bytes) {
    if (g_pe_img == NULL || g_heap_base == 0) {
        return 0;
    }
    if (bytes == 0) {
        bytes = 1;
    }
    if (bytes > (uint64_t)PE_HEAP_SIZE) {
        return 0;
    }
    uint64_t need = (bytes + PE_HEAP_HDR + 15) & ~15ULL;
    /* 空きリストから first-fit。 */
    uint64_t prev = 0;
    uint64_t cur = g_heap_free;
    while (cur != 0) {
        uint64_t sz = heap_blk_size(cur);
        uint64_t next = heap_blk_next(cur);
        if (sz >= need) {
            if (sz - need >= 32) {
                /* 後ろを空きブロックとして残す。 */
                uint64_t nb = cur + need;
                heap_blk_set(nb, sz - need, 0, next);
                heap_blk_set(cur, need, 1, 0);
                if (prev != 0) {
                    *(uint64_t *)(uintptr_t)(prev + 8) = nb;
                } else {
                    g_heap_free = nb;
                }
            } else {
                heap_blk_set(cur, sz, 1, 0);
                if (prev != 0) {
                    *(uint64_t *)(uintptr_t)(prev + 8) = next;
                } else {
                    g_heap_free = next;
                }
            }
            return cur + PE_HEAP_HDR;
        }
        prev = cur;
        cur = next;
    }
    /* フロンティアから切り出す。 */
    uint64_t at = g_heap_frontier;
    if (at < g_heap_base || at + need > g_heap_limit ||
        at + need < at) {
        return 0;
    }
    heap_blk_set(at, need, 1, 0);
    g_heap_frontier = at + need;
    return at + PE_HEAP_HDR;
}

/* 解放。成功で 1、無効なポインタは 0 (可視に失敗させる)。
 * NULL の解放は実物と同じく成功扱い。 */
static int heap_free(uint64_t ptr) {
    if (ptr == 0) {
        return 1;
    }
    uint64_t blk = ptr - PE_HEAP_HDR;
    if (!heap_blk_valid(blk) || !heap_blk_used(blk)) {
        return 0;
    }
    heap_blk_set(blk, heap_blk_size(blk), 0, 0);
    heap_insert_free(blk);
    return 1;
}

static uint64_t heap_realloc(uint64_t ptr, uint64_t bytes) {
    if (ptr == 0) {
        return heap_alloc(bytes);
    }
    if (bytes == 0) {
        heap_free(ptr);
        return 0;
    }
    uint64_t blk = ptr - PE_HEAP_HDR;
    if (!heap_blk_valid(blk) || !heap_blk_used(blk)) {
        return 0;
    }
    if (bytes > (uint64_t)PE_HEAP_SIZE) {
        return 0;
    }
    uint64_t sz = heap_blk_size(blk);
    uint64_t need = (bytes + PE_HEAP_HDR + 15) & ~15ULL;
    if (need <= sz) {
        if (sz - need >= 32) {
            /* 尾を切り離して空きへ戻す。 */
            uint64_t nb = blk + need;
            heap_blk_set(blk, need, 1, 0);
            heap_blk_set(nb, sz - need, 0, 0);
            heap_insert_free(nb);
        }
        return ptr;
    }
    uint64_t np = heap_alloc(bytes);
    if (np == 0) {
        return 0;
    }
    memcpy((void *)(uintptr_t)np, (const void *)(uintptr_t)ptr,
           (size_t)(sz - PE_HEAP_HDR));
    heap_free(ptr);
    return np;
}

/* 利用可能なバイト数 (要求サイズ以上になることがある、
 * 実物の HeapSize と同じ考え方)。無効なポインタは 0。 */
static uint64_t heap_size_of(uint64_t ptr) {
    if (ptr == 0) {
        return 0;
    }
    uint64_t blk = ptr - PE_HEAP_HDR;
    if (!heap_blk_valid(blk) || !heap_blk_used(blk)) {
        return 0;
    }
    return heap_blk_size(blk) - PE_HEAP_HDR;
}

/* 同時オープンの上限 (段階 C2 で 4 → 32)。 */
#define PE_MAX_FILES 32
#define PE_HANDLE_BASE 0x100
/* 書き込みバッファ (ゲストヒープ上に取る) の上限。
 * VFS の 1 ファイル上限 (4 MiB) より小さいのは、
 * ヒープ (16 MiB) をファイルで使い切らないため。 */
#define PE_FILE_WBUF_MAX (1024u * 1024u)

typedef struct {
    int used;
    int write_mode; /* 0 = 読み専用、1 = 書き、2 = 読み書き */
    int append;     /* 書き込みは常に末尾へ (a / a+) */
    char name[256];
    const char *data; /* 読み専用: VFS の中身 (借用) */
    size_t size;      /* 読み専用は VFS の長さ。バッファ
                       * 使用時は wlen と同じに保つ */
    size_t off;
    uint64_t wbuf; /* バッファ使用時のゲストヒープ上の
                    * アドレス (0 = 未確保) */
    size_t wcap;   /* バッファの容量 */
    size_t wlen;   /* バッファ内の内容の長さ */
} pe_file;

static pe_file g_pe_files[PE_MAX_FILES];

/* ゲストのカレントディレクトリ (VFS のルートが既定)。
 * SetCurrentDirectoryA で VFS にある接頭辞へだけ移れる。 */
static char g_pe_cwd[64] = ".\\";

/* ゲストの環境変数表 (小規模・固定)。 */
#define PE_MAX_ENV 8
typedef struct {
    int used;
    char name[32];
    char value[64];
} pe_env;
static pe_env g_pe_env[PE_MAX_ENV];

/* FindFirstFileA / FindNextFileA の状態。 */
#define PE_MAX_FINDS 2
typedef struct {
    int used;
    char pattern[64];
    int next_index; /* VFS の次の候補 */
} pe_find;
static pe_find g_pe_finds[PE_MAX_FINDS];

static void pe_reset_aux_state(void) {
    g_pe_cwd[0] = '.';
    g_pe_cwd[1] = '\\';
    g_pe_cwd[2] = '\0';
    for (int i = 0; i < PE_MAX_ENV; i++) {
        g_pe_env[i].used = 0;
    }
    for (int i = 0; i < PE_MAX_FINDS; i++) {
        g_pe_finds[i].used = 0;
    }
}

/* ゲストのメモリへ 16/32 ビットを書く (範囲検査つき)。 */
static int guest_write_u16(uint64_t ptr, uint16_t v) {
    if (!compat_ptr_ok(ptr, 2)) {
        return -1;
    }
    *(uint16_t *)(uintptr_t)ptr = v;
    return 0;
}

static int guest_write_u32(uint64_t ptr, uint32_t v) {
    if (!compat_ptr_ok(ptr, 4)) {
        return -1;
    }
    *(uint32_t *)(uintptr_t)ptr = v;
    return 0;
}

/* ゲストのメモリへ文字列を写す (終端込み)。収まらなければ -1。 */
static int guest_copy_out_str(uint64_t ptr, const char *s, size_t cap) {
    size_t n = strlen(s) + 1;
    if (cap < n || !compat_ptr_ok(ptr, n)) {
        return -1;
    }
    memcpy((void *)(uintptr_t)ptr, s, n);
    return 0;
}

/* Unix 秒を SYSTEMTIME (年・月・曜日・日・時・分・秒・ミリ秒)
 * の 8 個の u16 へ直す (Howard Hinnant の civil-from-days)。 */
static void unix_to_systemtime(uint64_t unix, uint16_t *st) {
    uint64_t days = unix / 86400;
    uint64_t secs = unix % 86400;
    uint64_t z = days + 719468;
    uint64_t era = z / 146097;
    uint64_t doe = z - era * 146097;
    uint64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    uint64_t y = yoe + era * 400;
    uint64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    uint64_t mp = (5 * doy + 2) / 153;
    uint64_t d = doy - (153 * mp + 2) / 5 + 1;
    uint64_t m = mp + (mp < 10 ? 3 : -9);
    if (m <= 2) {
        y++;
    }
    st[0] = (uint16_t)y;
    st[1] = (uint16_t)m;
    st[2] = (uint16_t)((days + 4) % 7); /* 1970-01-01 は木曜 */
    st[3] = (uint16_t)d;
    st[4] = (uint16_t)(secs / 3600);
    st[5] = (uint16_t)((secs / 60) % 60);
    st[6] = (uint16_t)(secs % 60);
    st[7] = 0;
}

/* FindFirstFileA のパターン照合: "*" は全部、"xxx*" は接頭辞、
 * "*.txt" は接尾辞、それ以外は完全一致。 */
static int find_pattern_match(const char *pattern, const char *name) {
    if (strcmp(pattern, "*") == 0 || strcmp(pattern, "*.*") == 0) {
        return 1;
    }
    size_t pn = strlen(pattern);
    if (pn > 0 && pattern[pn - 1] == '*') {
        size_t pre = pn - 1;
        return strncmp(name, pattern, pre) == 0;
    }
    if (pattern[0] == '*') {
        const char *suf = pattern + 1;
        size_t sl = strlen(suf), nl = strlen(name);
        return nl >= sl && strcmp(name + nl - sl, suf) == 0;
    }
    return strcmp(pattern, name) == 0;
}

/* VFS の i 番目のファイルを WIN32_FIND_DATAA (318 バイト) へ
 * 書く。構造: 属性 u32、時刻 3x8、サイズ上位 u32、下位 u32、
 * 予約 2x u32、名前 260、別名 14。 */
static int find_fill(uint64_t out_ptr, int index) {
    const char *name = vfs_file_name(index);
    if (name == NULL || !compat_ptr_ok(out_ptr, 318)) {
        return -1;
    }
    size_t len = 0;
    const char *data = vfs_read_ptr(name, &len);
    (void)data;
    uint8_t *p = (uint8_t *)(uintptr_t)out_ptr;
    memset(p, 0, 318);
    *(uint32_t *)(p + 0) = 0x80; /* FILE_ATTRIBUTE_NORMAL */
    *(uint32_t *)(p + 28) = (uint32_t)(len >> 32); /* nFileSizeHigh */
    *(uint32_t *)(p + 32) = (uint32_t)(len & 0xFFFFFFFF); /* nFileSizeLow */
    size_t nl = strlen(name);
    if (nl > 259) {
        nl = 259;
    }
    memcpy(p + 44, name, nl);
    return 0;
}

static void pe_gui_reset(void);
/* CRT (段階 C2) の状態リセット。定義は crt_dispatch の
 * 近くにある。 */
static void pe_crt_reset(void);
/* 協調スレッド (段階 C4) の状態リセット。定義は
 * crt_dispatch の手前にある。 */
static void pe_thread_reset(void);

void pe_set_context(const pe_info *info, const pe_io *io,
                    compat_image *img) {
    g_pe = info;
    if (io != NULL) {
        g_pe_io = *io;
    } else {
        memset(&g_pe_io, 0, sizeof(g_pe_io));
    }
    g_pe_img = img;
    g_last_error = 0;
    g_heap_base = (img != NULL) ? (uint64_t)(uintptr_t)img->brk_base
                                : 0;
    g_heap_limit = (g_heap_base != 0) ? g_heap_base + PE_HEAP_SIZE
                                      : 0;
    g_heap_frontier = g_heap_base;
    g_heap_free = 0;
    for (int i = 0; i < PE_MAX_FILES; i++) {
        g_pe_files[i].used = 0;
    }
    pe_reset_aux_state();
    pe_gui_reset();
    pe_crt_reset();
    pe_thread_reset();
    pe_modules_reset();
    pe_dllsvc_reset();
    pe_seh_reset();
}

void pe_clear_context(void) {
    g_pe = NULL;
    g_pe_img = NULL;
}

/* ゲストスタックのアドレス (compat_gate.S の保存並び:
 * 汎用レジスタ 15 個 + RIP/CS/RFLAGS の次が RSP)。 */
static uint64_t regs_guest_rsp(const compat_regs *r) {
    const uint64_t *q = (const uint64_t *)r;
    return q[18];
}

/* 5 番目以降の引数 (shadow space の後) を読む。 */
static uint64_t stack_arg(const compat_regs *r, int idx) {
    uint64_t rsp = regs_guest_rsp(r);
    uint64_t addr = rsp + 40 + (uint64_t)(idx - 5) * 8;
    if (!compat_ptr_ok(addr, 8)) {
        return 0;
    }
    return *(const uint64_t *)(uintptr_t)addr;
}

/* ゲストの文字列長 (終端込みで上限まで)。 */
static size_t guest_strlen(uint64_t ptr, size_t max) {
    size_t n = 0;
    while (n < max && compat_ptr_ok(ptr + n, 1) &&
           *(const char *)(uintptr_t)(ptr + n) != '\0') {
        n++;
    }
    return n;
}

static int guest_copy_in_str(uint64_t ptr, char *out, size_t cap) {
    size_t n = guest_strlen(ptr, cap);
    if (n >= cap) {
        return -1;
    }
    for (size_t i = 0; i <= n; i++) {
        out[i] = *(const char *)(uintptr_t)(ptr + i);
    }
    return 0;
}

/* 保護ファイル (compat.c と同じ考え方)。 */
static int pe_path_protected(const char *path) {
    static const char *const names[] = {
        ".account", "settings.txt", "allowlist.txt", "audit.log",
        "remote.conf", "remote.lock", "mail.conf", "bio.db",
        "pqkem.key", "pqsign.key", "fw.txt",
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        if (strcmp(path, names[i]) == 0) {
            return 1;
        }
    }
    size_t n = strlen(path);
    if (n >= 4 && strcmp(path + n - 4, ".key") == 0) {
        return 1;
    }
    return 0;
}

static pe_file *pe_file_of(uint64_t h) {
    if (h < PE_HANDLE_BASE || h >= PE_HANDLE_BASE + PE_MAX_FILES) {
        return NULL;
    }
    pe_file *f = &g_pe_files[h - PE_HANDLE_BASE];
    return f->used ? f : NULL;
}

/* バッファを need バイトまで広げる (ゲストヒープ)。
 * 失敗したら 0。内容は保持される。 */
static int pe_file_reserve(pe_file *f, size_t need) {
    if (need <= f->wcap) {
        return 1;
    }
    if (need > PE_FILE_WBUF_MAX) {
        return 0;
    }
    size_t cap = (f->wcap != 0) ? f->wcap : 4096;
    while (cap < need) {
        cap *= 2;
    }
    if (cap > PE_FILE_WBUF_MAX) {
        cap = PE_FILE_WBUF_MAX;
    }
    uint64_t nb;
    if (f->wbuf != 0) {
        nb = heap_realloc(f->wbuf, cap);
    } else {
        nb = heap_alloc(cap);
    }
    if (nb == 0) {
        return 0;
    }
    f->wbuf = nb;
    f->wcap = cap;
    return 1;
}

/* 既存の VFS 内容をバッファへ読み込む (読み書き用と
 * 追記用)。ファイルが無ければ空として成功する。 */
static int pe_file_load(pe_file *f) {
    size_t len = 0;
    const char *data = vfs_read_ptr(f->name, &len);
    if (data == NULL) {
        f->wlen = 0;
        f->size = 0;
        return 1;
    }
    if (len > PE_FILE_WBUF_MAX) {
        return 0;
    }
    if (!pe_file_reserve(f, (len != 0) ? len : 1)) {
        return 0;
    }
    if (len > 0) {
        memcpy((void *)(uintptr_t)f->wbuf, data, len);
    }
    f->wlen = len;
    f->size = len;
    return 1;
}

/* バッファの内容を VFS へ一括で出す。書き込みで開いた
 * ファイルは、まだ何も書いていなくても空ファイルとして
 * 書き出す (作成の意味論)。成功で 1。 */
static int pe_file_flush(pe_file *f) {
    if (f->write_mode == 0) {
        return 1;
    }
    const char *p = (f->wbuf != 0)
                        ? (const char *)(uintptr_t)f->wbuf
                        : "";
    return vfs_write(f->name, p, f->wlen) == 0;
}

static uint64_t pe_file_handle(const pe_file *f) {
    return PE_HANDLE_BASE + (uint64_t)(f - g_pe_files);
}

/* VFS ファイルを開く共通経路。mode は PE_OPEN_* で、
 * 失敗理由は *err へ Win32 のエラーコードで返す。 */
#define PE_OPEN_READ 1       /* 読み専用 (要存在) */
#define PE_OPEN_WRITE 2      /* 書き (新規 / 切り捨て) */
#define PE_OPEN_APPEND 3     /* 追記 (無ければ作る) */
#define PE_OPEN_RW_EXIST 4   /* 読み書き (要存在) */
#define PE_OPEN_RW_CREATE 5  /* 読み書き (無ければ作る) */
#define PE_OPEN_WRITE_KEEP 6 /* 書き (既存を読み込んで
                              * 位置 0 から上書き) */
static pe_file *pe_vfs_open(const char *name, int mode,
                            int *err) {
    if (pe_path_protected(name)) {
        *err = 5; /* ERROR_ACCESS_DENIED */
        return NULL;
    }
    /* VFS 自身の名前上限 (31 文字) を超える名前は、開く
     * 時点で可視に失敗させる。開けてから書き出しで
     * 静かに消える、ということが無いように (段階 C2)。 */
    if (strlen(name) > PRISM_VFS_MAX_NAME) {
        *err = 206; /* ERROR_FILENAME_EXCED_RANGE */
        return NULL;
    }
    for (int i = 0; i < PE_MAX_FILES; i++) {
        pe_file *f = &g_pe_files[i];
        if (f->used) {
            continue;
        }
        memset(f, 0, sizeof(*f));
        f->used = 1;
        size_t nl = strlen(name);
        if (nl + 1 > sizeof(f->name)) {
            f->used = 0;
            *err = 206; /* ERROR_FILENAME_EXCED_RANGE */
            return NULL;
        }
        memcpy(f->name, name, nl + 1);
        size_t len = 0;
        const char *data = vfs_read_ptr(name, &len);
        switch (mode) {
        case PE_OPEN_READ:
            if (data == NULL) {
                f->used = 0;
                *err = 2; /* ERROR_FILE_NOT_FOUND */
                return NULL;
            }
            f->data = data;
            f->size = len;
            return f;
        case PE_OPEN_WRITE:
            f->write_mode = 1;
            return f;
        case PE_OPEN_WRITE_KEEP:
            f->write_mode = 1;
            if (data != NULL && !pe_file_load(f)) {
                f->used = 0;
                *err = 112; /* ERROR_DISK_FULL 相当 */
                return NULL;
            }
            return f;
        case PE_OPEN_APPEND:
            f->write_mode = 1;
            f->append = 1;
            if (data != NULL && !pe_file_load(f)) {
                f->used = 0;
                *err = 112;
                return NULL;
            }
            f->off = f->wlen;
            return f;
        case PE_OPEN_RW_EXIST:
            if (data == NULL) {
                f->used = 0;
                *err = 2;
                return NULL;
            }
            f->write_mode = 2;
            if (!pe_file_load(f)) {
                f->used = 0;
                *err = 112;
                return NULL;
            }
            return f;
        case PE_OPEN_RW_CREATE:
            f->write_mode = 2;
            if (data != NULL && !pe_file_load(f)) {
                f->used = 0;
                *err = 112;
                return NULL;
            }
            return f;
        default:
            f->used = 0;
            *err = 87;
            return NULL;
        }
    }
    *err = 4; /* ERROR_TOO_MANY_OPEN_FILES */
    return NULL;
}

/* CRT (段階 C2) の stdio が使う位置つき読み書き。
 * 実体は CRT ブロック側 (前方宣言)。 */
static int64_t crt_file_read(pe_file *f, uint64_t dst,
                             size_t len);
static int64_t crt_file_write(pe_file *f, uint64_t src,
                              size_t len);

/* ファイルを閉じる (バッファは VFS へ出してから解放)。 */
static int pe_vfs_close(pe_file *f) {
    int ok = pe_file_flush(f);
    if (f->wbuf != 0) {
        heap_free(f->wbuf);
        f->wbuf = 0;
        f->wcap = 0;
    }
    f->used = 0;
    return ok;
}

static void write_out(const char *data, size_t len) {
    if (g_pe_io.io != NULL && g_pe_io.io->write_out != NULL) {
        g_pe_io.io->write_out(data, len);
    }
}

static int64_t win_write_file(uint64_t h, uint64_t buf, uint64_t n,
                              uint64_t written_ptr) {
    if (written_ptr != 0 && !compat_ptr_ok(written_ptr, 4)) {
        return 0;
    }
    uint32_t written = 0;
    if (h == 1 || h == 2) {
        if (!compat_ptr_ok(buf, (size_t)n)) {
            g_last_error = 998; /* ERROR_NOACCESS 相当 */
            return 0;
        }
        write_out((const char *)(uintptr_t)buf, (size_t)n);
        written = (uint32_t)n;
    } else {
        pe_file *f = pe_file_of(h);
        if (f == NULL || f->write_mode == 0) {
            g_last_error = 6; /* ERROR_INVALID_HANDLE */
            return 0;
        }
        int64_t w = crt_file_write(f, buf, (size_t)n);
        if (w < 0) {
            g_last_error = (w == -2) ? 998 : 112;
            return 0;
        }
        written = (uint32_t)w;
    }
    if (written_ptr != 0) {
        *(uint32_t *)(uintptr_t)written_ptr = written;
    }
    return 1;
}

static int64_t win_read_file(uint64_t h, uint64_t buf, uint64_t n,
                             uint64_t read_ptr) {
    if (read_ptr != 0 && !compat_ptr_ok(read_ptr, 4)) {
        return 0;
    }
    uint32_t got = 0;
    if (h == 0) {
        if (g_pe_io.io == NULL || g_pe_io.io->read_in == NULL) {
            return 0;
        }
        if (!compat_ptr_ok(buf, (size_t)n)) {
            g_last_error = 998;
            return 0;
        }
        int r = g_pe_io.io->read_in((char *)(uintptr_t)buf,
                                    (size_t)n);
        got = (r > 0) ? (uint32_t)r : 0;
    } else {
        pe_file *f = pe_file_of(h);
        if (f == NULL) {
            g_last_error = 6;
            return 0;
        }
        int64_t rd = crt_file_read(f, buf, (size_t)n);
        if (rd < 0) {
            g_last_error = (rd == -2) ? 998 : 6;
            return 0;
        }
        got = (uint32_t)rd;
    }
    if (read_ptr != 0) {
        *(uint32_t *)(uintptr_t)read_ptr = got;
    }
    return 1;
}

static int64_t win_create_file_impl(const char *name,
                                    uint32_t access,
                                    uint32_t disposition) {
    int want_write = (access & 0x40000000u) != 0; /* GENERIC_WRITE */
    int want_read = (access & 0x80000000u) != 0;  /* GENERIC_READ */
    /* disposition (段階 C2 で意味を持たせた):
     * 1 = CREATE_NEW、2 = CREATE_ALWAYS、3 = OPEN_
     * EXISTING、4 = OPEN_ALWAYS、5 = TRUNCATE_EXISTING。
     * 0 (未指定) は従来どおり書き込みは切り捨て。 */
    int exists = (vfs_read_ptr(name, NULL) != NULL);
    int mode;
    if (want_write && want_read) {
        if (disposition == 1 && exists) {
            g_last_error = 80; /* ERROR_FILE_EXISTS */
            return -1;
        }
        mode = (disposition == 3) ? PE_OPEN_RW_EXIST
                                  : PE_OPEN_RW_CREATE;
        if (disposition == 2 || disposition == 5) {
            /* CREATE_ALWAYS / TRUNCATE_EXISTING: 読み
             * 書きのまま内容だけ空にする。 */
            int err = 0;
            pe_file *f0 = pe_vfs_open(name, mode, &err);
            if (f0 == NULL) {
                g_last_error = (uint32_t)err;
                return -1;
            }
            f0->wlen = 0;
            f0->size = 0;
            f0->off = 0;
            return (int64_t)pe_file_handle(f0);
        }
    } else if (want_write) {
        if (disposition == 1 && exists) {
            g_last_error = 80;
            return -1;
        }
        if (disposition == 3) {
            if (!exists) {
                g_last_error = 2;
                return -1;
            }
            mode = PE_OPEN_WRITE_KEEP;
        } else {
            mode = PE_OPEN_WRITE;
        }
    } else {
        mode = PE_OPEN_READ;
    }
    int err = 0;
    pe_file *f = pe_vfs_open(name, mode, &err);
    if (f == NULL) {
        g_last_error = (uint32_t)err;
        return -1;
    }
    return (int64_t)pe_file_handle(f);
}

static int64_t win_create_file(compat_regs *r) {
    char name[256];
    if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0) {
        g_last_error = 123; /* ERROR_INVALID_NAME 相当 */
        return -1;
    }
    return win_create_file_impl(name, (uint32_t)r->rdx,
                                (uint32_t)stack_arg(r, 5));
}

static int sync_close(uint64_t h);

static int64_t win_close_handle(uint64_t h) {
    if (h <= 2) {
        return 1; /* 標準ハンドルは閉じない */
    }
    /* 段階 C4: 同期オブジェクトのハンドル。 */
    if (sync_close(h)) {
        return 1;
    }
    pe_file *f = pe_file_of(h);
    if (f == NULL) {
        g_last_error = 6;
        return 0;
    }
    return pe_vfs_close(f) ? 1 : 0;
}

/* ---- CRT データページと起動列 (段階 C2) ---- */

/* CRT データページ先頭のゲストアドレス。ヒープの
 * ちょうど 1 ページ前 (配置は pe.h の契約)。 */
static uint64_t crtdata_va(void) {
    return (g_heap_base != 0) ? g_heap_base - PE_CRT_DATA_SIZE
                              : 0;
}

void pe_crt_data_init(uint8_t *page, uint64_t page_va,
                      const char *image_name) {
    memset(page, 0, PE_CRT_DATA_SIZE);
    /* _fmode は _O_TEXT (0x4000)、_commode は 0、
     * __mb_cur_max は 1 (この層の多バイト変換は最大でも
     * 2 バイトだが、既定ロケール "C" の値は 1)。 */
    *(int32_t *)(page + PE_CRT_OFF_FMODE) = 0x4000;
    *(int32_t *)(page + PE_CRT_OFF_MBCURMAX) = 1;
    uint64_t empty = page_va + PE_CRT_OFF_EMPTYENV;
    *(uint64_t *)(page + PE_CRT_OFF_ENVIRON) = empty;
    *(uint64_t *)(page + PE_CRT_OFF_INITENV) = empty;
    *(uint64_t *)(page + PE_CRT_OFF_PGMPTR) =
        page_va + PE_CRT_OFF_PGMNAME;
    if (image_name != NULL) {
        size_t n = strlen(image_name);
        if (n > 127) {
            n = 127;
        }
        memcpy(page + PE_CRT_OFF_PGMNAME, image_name, n);
    }
    /* _iob: 先頭 3 件は標準入出力 (_file = 0 / 1 / 2、
     * _flag は読み / 書き)。残りは _file = -1 (空き)。
     * 状態の正はホスト側の表 (g_crt_stdio) で、ここは
     * ゲストから見た見かけの整合用。 */
    for (int i = 0; i < PE_CRT_IOB_COUNT; i++) {
        uint8_t *fp = page + PE_CRT_OFF_IOB +
                      (size_t)i * PE_CRT_IOB_SIZE;
        *(int32_t *)(fp + 24) = 0;        /* _flag */
        *(int32_t *)(fp + 28) = -1;       /* _file */
    }
    for (int i = 0; i < 3; i++) {
        uint8_t *fp = page + PE_CRT_OFF_IOB +
                      (size_t)i * PE_CRT_IOB_SIZE;
        *(int32_t *)(fp + 24) = (i == 0) ? 1 : 2;
        *(int32_t *)(fp + 28) = i;
    }
    /* 段階 C3: UCRT の __p__* が返す実体。argc は 0、
     * argv / wargv は空配列、_wenviron は空のワイド
     * 環境配列を指す (ゲスト側 CRT が実物を書き込む
     * 前の初期状態)。 */
    *(uint64_t *)(page + PE_CRT_OFF_ARGVP) =
        page_va + PE_CRT_OFF_EMPTYENV;
    *(uint64_t *)(page + PE_CRT_OFF_WARGVP) =
        page_va + PE_CRT_OFF_WEMPTYENV;
    *(uint64_t *)(page + PE_CRT_OFF_WENVIRON) =
        page_va + PE_CRT_OFF_WEMPTYENV;
    /* 時刻系データ: タイムゾーンデータベースが無い
     * ため UTC (daylight = 0、timezone = 0、名前は
     * "UTC")。_tzset が呼ばれたら同じ値へ寄せる。 */
    *(uint64_t *)(page + PE_CRT_OFF_TZNAME) =
        page_va + PE_CRT_OFF_TZNAME_STR;
    *(uint64_t *)(page + PE_CRT_OFF_TZNAME + 8) =
        page_va + PE_CRT_OFF_TZNAME_STR + 64;
    memcpy(page + PE_CRT_OFF_TZNAME_STR, "UTC", 4);
    memcpy(page + PE_CRT_OFF_TZNAME_STR + 64, "UTC", 4);
    /* __security_cookie の既定値。ゲスト側の
     * _security_init_cookie が GetSystemTimeAsFile
     * Time 等から再生成して上書きする想定で、ここは
     * 実物の既定値と同じ定数を置く。 */
    *(uint64_t *)(page + PE_CRT_OFF_SECCOOKIE) =
        0x00002B992DDFA232ULL;
    /* __lc_codepage は "C" ロケールなので 0。 */
    *(int32_t *)(page + PE_CRT_OFF_LCCP) = 0;
    /* localeconv 用の struct lconv ("C" ロケール)。
     * 文字列は同じページ内の置き場を指す。数値の
     * 文字フィールドは未定義を表す 127 (CHAR_MAX)。 */
    {
        uint8_t *lc = page + PE_CRT_OFF_LCONV;
        uint64_t str_base = page_va + PE_CRT_OFF_LCONV_STR;
        static const char *const strs[10] = {
            ".", "", "", "", "", "", "", "", "", "-",
        };
        for (int i = 0; i < 10; i++) {
            *(uint64_t *)(lc + (size_t)i * 8) =
                str_base + (uint64_t)i * 8;
            memcpy(page + PE_CRT_OFF_LCONV_STR +
                       (size_t)i * 8,
                   strs[i], strlen(strs[i]) + 1);
        }
        for (int i = 80; i < 96; i++) {
            lc[i] = 127;
        }
    }
}

int pe_import_is_data(const pe_import *imp) {
    if (imp == NULL || imp->by_ordinal) {
        return 0;
    }
    uint32_t cat = 0;
    switch (pe_dll_kind(imp->dll, &cat)) {
    case PE_DLL_CRT_ALL:
    case PE_DLL_UCRTBASE:
        return crt_data_ok(imp->func, PE_CAT_ALL);
    case PE_DLL_CRT_CAT:
        return crt_data_ok(imp->func, cat);
    case PE_DLL_VCRUNTIME:
        return vcruntime_data_sym(imp->func) != NULL;
    default:
        return 0;
    }
}

uint64_t pe_data_import_va(const pe_import *imp,
                           uint64_t crtdata) {
    if (!pe_import_is_data(imp) || crtdata == 0) {
        return 0;
    }
    const pe_data_sym *s = crt_data_sym(imp->func);
    if (s != NULL) {
        return crtdata + s->off;
    }
    s = vcruntime_data_sym(imp->func);
    return (s != NULL) ? crtdata + s->off : 0;
}

/* 起動列の状態: 呼び出し中の印。pe_wndproc_returned
 * が印を見て PE_GUI_Y_STARTUP_RET を立てる。進行
 * 状態は pe_startup_next の近くの静的変数が持つ。 */
static int g_startup_inflight;

/* 段階 C5 の呼び出し中印と前方宣言 (実体は DLL
 * サービス / SEH の節)。pe_wndproc_returned が
 * g_call_len の印と照らして戻りを振り分ける
 * (呼び出し中に割り込んだ GUI 呼び出しの戻りを
 * 誤って拾わないため)。 */
static int g_dllsvc_inflight;
static int g_dllsvc_call_len_mark;
static int g_exn_inflight;
static uint64_t g_exn_call_seq; /* 発行中の例外呼び出しの世代 */
static int g_exn_call_len_mark;
static int64_t dllsvc_call_returned(uint64_t result);
static int64_t exn_call_returned(uint64_t result);
static int seh_c_specific_handler(compat_regs *r,
                                  int64_t *out);

/* 起動列 (段階 C5 で登録簿ベースに拡張): DLL を
 * 読み込み順 (依存順) に、最後に EXE を処理する。
 * 各モジュールは TLS コールバック列の後に DllMain
 * (DLL のみ) を DLL_PROCESS_ATTACH で呼ぶ。DllMain
 * が FALSE を返したら起動は失敗する。 */
static int g_startup_pos; /* 0..count-1 (登録順の写像) */
static int g_startup_cb;
static int g_startup_main_done;
static int g_startup_failed_flag;
static uint64_t g_startup_last_result;
static int g_startup_last_main;

int pe_startup_failed(void) { return g_startup_failed_flag; }

int pe_startup_next(uint64_t *fn, uint64_t args[4]) {
    if (g_pe == NULL || g_pe_img == NULL ||
        g_startup_inflight || g_startup_failed_flag) {
        return 0;
    }
    if (g_module_count == 0) {
        /* 登録簿が無い文脈 (ホストテスト等) では
         * EXE の TLS コールバックだけの従来列。 */
        if (!g_pe->tls_present) {
            return 0;
        }
        while (g_startup_cb < g_pe->tls_callback_count) {
            uint64_t rva = g_pe->tls_callbacks[g_startup_cb++];
            if (rva == 0) {
                continue;
            }
            *fn = g_pe_img->base + rva;
            args[0] = g_pe_img->base;
            args[1] = 1;
            args[2] = 0;
            args[3] = 0;
            g_startup_inflight = 1;
            g_startup_last_main = 0;
            return 1;
        }
        return 0;
    }
    if (g_startup_last_main) {
        g_startup_last_main = 0;
        if (g_startup_last_result == 0) {
            /* DllMain が FALSE: 起動を失敗させる。 */
            g_startup_failed_flag = 1;
            return 0;
        }
    }
    while (g_startup_pos < g_module_count) {
        int mi = (g_startup_pos + 1) % g_module_count;
        const pe_module *m = &g_modules[mi];
        const pe_module_desc *d = &m->desc;
        while (g_startup_cb < d->tls_callback_count) {
            uint64_t rva = d->tls_callbacks[g_startup_cb++];
            if (rva == 0) {
                continue;
            }
            *fn = m->base + rva;
            args[0] = m->base; /* hModule */
            args[1] = 1;       /* DLL_PROCESS_ATTACH */
            args[2] = 0;       /* 予約 (lpReserved) */
            args[3] = 0;
            g_startup_inflight = 1;
            g_startup_last_main = 0;
            return 1;
        }
        if (!m->is_exe && d->entry_rva != 0 &&
            !g_startup_main_done) {
            g_startup_main_done = 1;
            *fn = m->base + d->entry_rva;
            args[0] = m->base;
            args[1] = 1;
            args[2] = 0;
            args[3] = 0;
            g_startup_inflight = 1;
            g_startup_last_main = 1;
            return 1;
        }
        g_startup_pos++;
        g_startup_cb = 0;
        g_startup_main_done = 0;
    }
    return 0;
}



/* ================================================================
 * GUI コア (USER32 / GDI32、27H2 段階 3 + 段階 4)
 *
 * 窓はゲスト窓サーフェス (COMPAT_FB_WIDTH x COMPAT_FB_HEIGHT)
 * の内側のクライアント矩形として置く。子窓は親の
 * クライアント原点からの相対座標で作り、サーフェス内の
 * 絶対座標で保持する。BUTTON / STATIC / EDIT の標準
 * コントロールはホストが実装し (描画・入力・通知)、
 * MessageBoxA はモーダルな箱をホストが描いて待つ。
 * 描画は compat_ext_io の fb_* フック経由 (窓のクライアント
 * 矩形で切り取る)。
 * WndProc の呼び出しと GetMessage の待ちは yield 手順で
 * ランナーに渡す (pe.h の契約を参照)。
 * ================================================================ */

#define WM_CREATE 0x0001u
#define WM_DESTROY 0x0002u
#define WM_SETTEXT 0x000Cu
#define WM_GETTEXT 0x000Du
#define WM_GETTEXTLENGTH 0x000Eu
#define WM_PAINT 0x000Fu
#define WM_CLOSE 0x0010u
#define WM_QUIT 0x0012u
#define WM_ERASEBKGND 0x0014u
#define WM_COMMAND 0x0111u
#define WM_INITDIALOG 0x0110u
#define WM_TIMER 0x0113u
#define WM_NCCREATE 0x0081u
#define WM_KEYDOWN 0x0100u
#define WM_KEYUP 0x0101u
#define WM_CHAR 0x0102u
#define WM_HSCROLL 0x0114u
#define WM_VSCROLL 0x0115u
#define WM_MOUSEMOVE 0x0200u
#define WM_LBUTTONDOWN 0x0201u
#define WM_LBUTTONUP 0x0202u

/* コントロールの通知コード (WM_COMMAND の上位ワード)。 */
#define BN_CLICKED 0u
#define STN_CLICKED 0u
#define EN_CHANGE 0x0300u
/* ボタンメッセージ。 */
#define BM_GETCHECK 0x00F0u
#define BM_SETCHECK 0x00F1u
#define BM_CLICK 0x00F5u
/* スタイルの下位ニブル (ボタン種別) と各種フラグ。 */
#define BS_PUSHBUTTON 0x00000000u
#define BS_CHECKBOX 0x00000002u
#define BS_AUTOCHECKBOX 0x00000003u
#define SS_NOTIFY 0x00000100u
#define ES_MULTILINE 0x0004u
#define ES_PASSWORD 0x0020u
#define ES_READONLY 0x0800u
/* EDIT の EM_* メッセージ (段階 9、段階 11 で追加)。 */
#define EM_GETSEL 0x00B0u
#define EM_SETSEL 0x00B1u
#define EM_GETMODIFY 0x00B8u
#define EM_SETMODIFY 0x00B9u
#define EM_GETLINECOUNT 0x00BAu
#define EM_LINEINDEX 0x00BBu
#define EM_LINELENGTH 0x00C1u
#define EM_REPLACESEL 0x00C2u
#define EM_GETLINE 0x00C4u
#define EM_SETLIMITTEXT 0x00C5u /* == EM_LIMITTEXT */
#define EM_CANUNDO 0x00C6u
#define EM_UNDO 0x00C7u
#define EM_SETPASSWORDCHAR 0x00CCu
#define EM_SETREADONLY 0x00CFu
#define EM_GETPASSWORDCHAR 0x00D2u
#define EM_GETLIMITTEXT 0x00D5u
/* EDIT の文字数上限 (ゲストから見た文字数)。既定は
 * 段階 7 までの 127、EM_SETLIMITTEXT で内部バッファ
 * の上限 (511) まで広げられる。 */
#define PE_EDIT_DEFAULT_LIMIT 127
#define PE_EDIT_MAX_LIMIT 511
#define WS_CHILD 0x40000000u
/* 拡張スタイル (段階 15): 保持と取得は全ビット、
 * 当たり判定への反映は TRANSPARENT だけ。段階 16 で
 * TOPMOST (最前面バンド) と NOACTIVATE (クリックで
 * アクティブ化しない) にも実効果を持たせた。 */
#define WS_EX_TOPMOST 0x00000008u
#define WS_EX_TRANSPARENT 0x00020000u
#define WS_EX_NOACTIVATE 0x08000000u
/* GetWindowLongA の添字 (段階 15)。 */
#define GWL_EXSTYLE (-20)
#define GWL_STYLE (-16)
#define GWL_ID (-12)
#define GWL_HWNDPARENT (-8)

/* クリップボードの形式 (段階 7 で CF_TEXT、段階 12 で
 * CF_UNICODETEXT、段階 15 で CF_DIB / CF_DIBV5 を追加)。 */
#define CF_TEXT 1u
#define CF_BITMAP 2u
#define CF_DIB 8u
#define CF_UNICODETEXT 13u
#define CF_DIBV5 17u
/* SetWindowPos のフラグと挿入先 (段階 7)。 */
#define SWP_NOSIZE 0x0001u
#define SWP_NOMOVE 0x0002u
#define SWP_NOZORDER 0x0004u
#define SWP_NOREDRAW 0x0008u
#define SWP_NOACTIVATE 0x0010u
#define SWP_SHOWWINDOW 0x0040u
#define SWP_HIDEWINDOW 0x0080u
#define PE_HWND_TOP ((uint64_t)0)
#define PE_HWND_BOTTOM ((uint64_t)1)
#define PE_HWND_TOPMOST ((uint64_t)-1)
#define PE_HWND_NOTOPMOST ((uint64_t)-2)

/* スクロールバーと小物 (段階 8)。SB_ の通知コードは
 * 水平・垂直で同じ値 (LINEUP == LINELEFT 等)。 */
#define SBS_HORZ 0x0000u
#define SBS_VERT 0x0001u
#define SB_HORZ 0
#define SB_VERT 1
#define SB_CTL 2
#define SB_LINEUP 0u        /* == SB_LINELEFT */
#define SB_LINEDOWN 1u      /* == SB_LINERIGHT */
#define SB_PAGEUP 2u        /* == SB_PAGELEFT */
#define SB_PAGEDOWN 3u      /* == SB_PAGERIGHT */
#define SB_THUMBPOSITION 4u
#define SB_THUMBTRACK 5u
#define SB_TOP 6u           /* == SB_LEFT */
#define SB_BOTTOM 7u        /* == SB_RIGHT */
#define SB_ENDSCROLL 8u
#define SIF_RANGE 0x0001u
#define SIF_PAGE 0x0002u
#define SIF_POS 0x0004u
#define SIF_DISABLENOSCROLL 0x0008u
#define SIF_TRACKPOS 0x0010u
#define SBM_SETPOS 0x00E0u
#define SBM_GETPOS 0x00E1u
#define SBM_SETRANGE 0x00E2u
#define SBM_GETRANGE 0x00E3u
#define SBM_SETRANGEREDRAW 0x00E6u
#define SBM_SETSCROLLINFO 0x00E9u
#define SBM_GETSCROLLINFO 0x00EAu
#define WS_DISABLED 0x08000000u
/* GetWindow の関係コード。 */
#define GW_HWNDFIRST 0u
#define GW_HWNDLAST 1u
#define GW_HWNDNEXT 2u
#define GW_HWNDPREV 3u
#define GW_OWNER 4u
#define GW_CHILD 5u
#define GW_ENABLEDPOPUP 6u

/* ダイアログテンプレート (段階 9)。DS_SETFONT が
 * あるときだけフォント情報 (ポイント数と書体名) が
 * テンプレートに続く。ダイアログ単位からピクセルへ
 * の換算は pe.h の注記参照。 */
#define DS_SETFONT 0x00000040u
/* DS_SHELLFONT は DS_SETFONT と DS_FIXEDSYS (0x08) の
 * 合成 (段階 14 で EX のフォントブロック判定に使う)。 */
#define DS_SHELLFONT 0x00000048u
#define PE_DLG_FACE 0xF0F0F0u /* ダイアログの地の色 */
#define PE_DLG_MAX 4          /* 同時に存在できる数 */
#define PE_DLG_MAX_ITEMS 12   /* テンプレートの項目上限 */
#define PE_DLG_TMPL_MAX 8192  /* テンプレートの最大長 */

/* COMBOBOX とダイアログのキー処理 (段階 10)。
 * IDOK / IDCANCEL は MessageBox の戻り値と同じ値。 */
#define IDOK 1
#define IDCANCEL 2
#define WS_TABSTOP 0x00010000u
#define BS_DEFPUSHBUTTON 0x00000001u
#define ES_WANTRETURN 0x00001000u
#define DM_GETDEFID 0x0400u
#define DM_SETDEFID 0x0401u
/* COMBOBOX の種別は style の下位 2 ビット。 */
#define CBS_SIMPLE 0x0001u
#define CBS_DROPDOWN 0x0002u
#define CBS_DROPDOWNLIST 0x0003u
#define CBS_OWNERDRAWFIXED 0x0010u
#define CBS_OWNERDRAWVARIABLE 0x0020u
#define CBS_SORT 0x0100u
#define CB_GETEDITSEL 0x0140u
#define CB_LIMITTEXT 0x0141u
#define CB_SETEDITSEL 0x0142u
#define CB_ADDSTRING 0x0143u
#define CB_DELETESTRING 0x0144u
#define CB_GETCOUNT 0x0146u
#define CB_GETCURSEL 0x0147u
#define CB_GETLBTEXT 0x0148u
#define CB_GETLBTEXTLEN 0x0149u
#define CB_INSERTSTRING 0x014Au
#define CB_RESETCONTENT 0x014Bu
#define CB_SETCURSEL 0x014Eu
#define CB_SHOWDROPDOWN 0x014Fu
#define CB_GETDROPPEDSTATE 0x0157u
/* ドロップ矩形と項目の高さ (段階 13)。 */
#define CB_GETDROPPEDCONTROLRECT 0x015Eu
#define CB_GETITEMHEIGHT 0x0154u
/* 検索と項目データ (段階 12)。 */
#define CB_FINDSTRING 0x014Cu
#define CB_SELECTSTRING 0x014Du
#define CB_FINDSTRINGEXACT 0x0158u
#define CB_GETITEMDATA 0x0150u
#define CB_SETITEMDATA 0x0151u
#define CB_ERR (-1)
#define CBN_SELCHANGE 1u
#define CBN_EDITCHANGE 5u
#define CBN_DROPDOWN 7u
#define CBN_CLOSEUP 8u
#define CBN_SELENDOK 9u
#define CBN_SELENDCANCEL 10u
/* 編集部の高さとドロップボタンの幅 (px)。編集部の
 * 高さはテンプレート項目の標準的な高さ (12 単位 =
 * 24px) に合わせる。ドロップ一覧の行高は LISTBOX と
 * 同じ PE_LB_ROW_H、最大表示行数は 8。 */
#define PE_CB_EDIT_H 24
#define PE_CB_BTN_W 18
#define PE_CB_MAX_ROWS 8

#define WS_VISIBLE 0x10000000u
#define CW_USEDEFAULT ((int32_t)0x80000000)

#define PE_HWND_BASE 0x5000
#define PE_HDC_BASE 0x6000
#define PE_OBJ_BASE 0x7000
#define PE_STOCK_BASE 0x8000
#define PE_ATOM_BASE 0xC000
#define PE_MAX_CLASSES 8
#define PE_MAX_WINDOWS 16
#define PE_MAX_GOBJECTS 16
#define PE_MSGQ_LEN 32
#define PE_CALL_DEPTH 4
#define PE_WAIT_DEPTH 4
#define CLR_INVALID 0xFFFFFFFFu
#define PE_COLOR_NONE 0xFFFFFFFFu /* 透明 (NULL ブラシ) */

typedef struct {
    int used;
    char name[32];
    uint64_t wndproc;
    uint32_t style;
    uint32_t bg_color;
} pe_class;

/* ホスト実装コントロールの種別 (pe_window.ctrl)。 */
#define PE_CTRL_NONE 0
#define PE_CTRL_BUTTON 1
#define PE_CTRL_STATIC 2
#define PE_CTRL_EDIT 3
#define PE_CTRL_LISTBOX 4
#define PE_CTRL_SCROLLBAR 5
#define PE_CTRL_COMBOBOX 6

/* LISTBOX のメッセージと通知 (段階 5)。 */
#define LB_ADDSTRING 0x0180u
#define LB_INSERTSTRING 0x0181u
#define LB_DELETESTRING 0x0182u
#define LB_RESETCONTENT 0x0184u
#define LB_SETCURSEL 0x0186u
#define LB_GETCURSEL 0x0188u
#define LB_GETTEXT 0x0189u
#define LB_GETTEXTLEN 0x018Au
#define LB_GETCOUNT 0x018Bu
#define LBS_SORT 0x0002u
/* 検索と項目データ (段階 12)。 */
#define LB_FINDSTRING 0x018Fu
#define LB_SELECTSTRING 0x018Cu
#define LB_FINDSTRINGEXACT 0x01A2u
#define LB_GETITEMDATA 0x0199u
#define LB_SETITEMDATA 0x019Au
/* 項目の高さ (段階 13)。LB_SETCARETINDEX /
 * LB_GETCARETINDEX は未対応 (理由は pe.h)。 */
#define LB_GETITEMHEIGHT 0x01A1u
/* キャレット (段階 16): 選択と独立したフォーカス
 * 項目。値は実物どおり。 */
#define LB_SETCARETINDEX 0x0197u
#define LB_GETCARETINDEX 0x019Fu
/* オーナードロー (段階 14): 親へ届ける測定と描画の
 * 依頼。値は実物どおり。 */
#define WM_DRAWITEM 0x002Bu
#define WM_MEASUREITEM 0x002Cu
#define ODT_MENU 1u
#define ODT_LISTBOX 2u
#define ODT_COMBOBOX 3u
#define ODA_DRAWENTIRE 0x0001u
#define ODA_SELECT 0x0002u
#define ODA_FOCUS 0x0004u
#define ODS_SELECTED 0x0001u
#define ODS_GRAYED 0x0002u
#define ODS_DISABLED 0x0004u
#define ODS_FOCUS 0x0008u
/* ODS_CHECKED は実物どおり 0x0008。段階 14 以来この層の
 * ODS_FOCUS も 0x0008 で、ビットが重なる。DRAWITEMSTRUCT
 * では CtlType で意味が決まる (メニュー項目にフォーカス
 * 状態は渡さず、コントロールにチェック状態は渡さない)
 * ため、実際の配送で両義になることは無い。 */
#define ODS_CHECKED 0x0008u
#define LBS_OWNERDRAWFIXED 0x0010u
#define LBS_OWNERDRAWVARIABLE 0x0020u
#define LB_ERR (-1)
#define LBN_SELCHANGE 1u
#define LBN_DBLCLK 2u
/* ホストのダブルクリック間隔 (ms)。実時間で測るため、
 * テスト系の入力遅延にも収まる 1000ms とする。 */
#define PE_DBLCLK_MS 1000u
#define PE_LB_MAX_ITEMS 32
#define PE_LB_ITEM_LEN 48
#define PE_LB_ROW_H 20

/* メニュー (段階 5)。ハンドルは PE_MENU_BASE + 連番。 */
#define PE_MENU_BASE 0x9000
#define PE_MAX_MENUS 16 /* 段階 13: 深いサブメニューの連鎖に備えて 8 → 16 */
#define PE_MENU_MAX_ITEMS 16
#define PE_MENU_TEXT_LEN 32
#define PE_MENUBAR_H 24
#define PE_POPUP_ROW_H 22
#define MF_STRING 0x0000u
#define MF_GRAYED 0x0001u
#define MF_DISABLED 0x0002u
#define MF_CHECKED 0x0008u
#define MF_POPUP 0x0010u
#define MF_SEPARATOR 0x0800u
#define MF_OWNERDRAW 0x0100u
#define TPM_RETURNCMD 0x0100u
#define TPM_NONOTIFY 0x0080u

typedef struct {
    uint32_t id;
    uint32_t flags;
    int sub; /* サブメニューのスロット (-1 = 無し) */
    char text[PE_MENU_TEXT_LEN];
    /* オーナードロー (段階 15): MF_OWNERDRAW のとき
     * AppendMenuA の第 4 引数は文字列ではなく項目
     * データ (DWORD) で、data に保持する。od_w / od_h
     * は WM_MEASUREITEM で所有者が決めた寸法
     * (0 = 未測定で既定を使う)。 */
    uint32_t data;
    int od_w;
    int od_h;
} pe_menu_item;

typedef struct {
    int used;
    int count;
    pe_menu_item items[PE_MENU_MAX_ITEMS];
} pe_menu;

typedef struct {
    int used;
    int cls;
    uint64_t wndproc;
    int32_t x, y;
    uint32_t w, h;
    int visible;
    int dirty;
    int painting;
    /* 窓の文字列。段階 9 で EDIT の上限引き上げ
     * (EM_SETLIMITTEXT) に合わせて 512 へ広げた。
     * EDIT 以外の窓の文字列は win_set_text が従来
     * どおり 127 文字で切り取るので、タイトル等の
     * 実質の上限は変わらない。 */
    char title[512];
    /* 段階 4: 子窓とコントロール。x/y はサーフェス内の
     * 絶対座標で保持する (作成時に親クライアント原点を
     * 加える)。ctrl が PE_CTRL_NONE でない窓はホストが
     * 描画と入力を担い、wndproc は 0。 */
    int parent;      /* 親スロット (-1 = トップレベル) */
    int ctrl;        /* PE_CTRL_* */
    uint64_t ctrl_id; /* 作成時の HMENU (コントロール ID) */
    uint32_t style;
    /* 拡張スタイルと文脈ヘルプ ID (段階 15):
     * CreateWindowExA の dwExStyle と DLGTEMPLATEEX の
     * exStyle / helpID を保持する。取得は
     * GetWindowLongA (GWL_EXSTYLE) と
     * GetWindowContextHelpId。描画や入力への反映は
     * WS_EX_TRANSPARENT の当たり判定だけ (pe.h 参照)。 */
    uint32_t ex_style;
    uint32_t help_id;
    /* バー項目のオーナードロー描画待ち (段階 15)。
     * ビットはメニューの項目インデックス。
     * menu_od_mask は DRAWENTIRE、menu_od_sel_mask は
     * 選択状態の変化 (ポップアップの開閉)。 */
    uint32_t menu_od_mask;
    uint32_t menu_od_sel_mask;
    int checked;     /* チェックボックスの状態 */
    int menu;        /* 付けられたメニューのスロット (-1) */
    /* LISTBOX の状態 (段階 5)。 */
    int lb_count;
    int lb_sel;      /* 選択中の項目 (-1 = 無し) */
    int lb_top;      /* 表示先頭の項目 */
    char lb_items[PE_LB_MAX_ITEMS][PE_LB_ITEM_LEN];
    /* 項目データ (段階 12): LB_SETITEMDATA /
     * CB_SETITEMDATA の 32bit 値。文字列と並行に
     * 保持し、挿入・削除・ソートで一緒に動く。
     * 既定は 0。 */
    uint32_t lb_data[PE_LB_MAX_ITEMS];
    /* オーナードロー (段階 14): lb_item_h は
     * WM_MEASUREITEM で決まった行高 (0 = 既定の
     * PE_LB_ROW_H)。od_measure_ptr / od_draw_ptr は
     * ゲストヒープ上の MEASUREITEMSTRUCT /
     * DRAWITEMSTRUCT (コントロールごとに 1 つを
     * 使い回し、解放しない)。
     * od_*_mask は描画依頼待ちの項目ビット
     * (DRAWENTIRE / 選択変化 / フォーカス変化)。
     * ホストの描画文脈ではゲストを呼べないので、
     * 描く代わりに印だけ立て、配送はゲストへ戻れる
     * 文脈 (API の境界とコールバックの戻り際) で
     * 行う。od_empty_dirty は項目 0 件のときの
     * DRAWENTIRE (itemID -1) 待ち。 */
    int lb_item_h;
    uint64_t od_measure_ptr;
    uint64_t od_draw_ptr;
    uint32_t od_draw_mask;
    uint32_t od_sel_mask;
    uint32_t od_foc_mask;
    int od_empty_dirty;
    /* オーナードロー可変高 (段階 16): OWNERDRAWVARIABLE
     * の項目ごとの高さ (0 = 未測定で既定の
     * PE_LB_ROW_H)。項目の挿入・削除と一緒にずれる。
     * od_measure_mask は項目ごとの WM_MEASUREITEM の
     * 配送待ちビット (追加・挿入で立つ)。 */
    int lb_hs[PE_LB_MAX_ITEMS];
    uint32_t od_measure_mask;
    /* コンボの表示部の描画待ち (段階 16): オーナー
     * ドローの DROPDOWNLIST で、閉じた表示部 (選択中
     * 項目の描画) をゲストへ依頼する印。 */
    int od_disp_dirty;
    /* LISTBOX のキャレット (段階 16): 選択と独立した
     * フォーカス項目 (LB_SETCARETINDEX /
     * LB_GETCARETINDEX)。-1 = 項目が無い。キー操作と
     * クリックでは選択と一緒に動き、プログラムからの
     * 選択変更では動かない。 */
    int lb_caret;
    /* EDIT のキャレットと表示先頭行 (段階 7、複数行
     * EDIT 用。単一行では caret は末尾に固定される)。 */
    int caret;       /* title 内のバイト位置 */
    int ed_top;      /* 表示先頭の行番号 */
    /* EDIT の選択範囲と制限 (段階 9)。sel_lo/sel_hi は
     * title 内のバイト位置 (sel_lo <= sel_hi)、caret が
     * 動く側の端。ed_limit はゲストから見た文字数の
     * 上限 (EM_SETLIMITTEXT、既定 127)。
     * ed_readonly は EM_SETREADONLY と ES_READONLY。 */
    int sel_lo, sel_hi;
    int ed_limit;
    int ed_readonly;
    /* EDIT の取り消し・変更状態・パスワード文字
     * (段階 11)。ed_undo は 1 段だけの取り消し用
     * スナップショット (本文 + キャレット + 選択)、
     * EM_UNDO は現在状態と交換する (2 回目でやり直し
     * 相当になる単一段の意味論)。ed_canundo は有効な
     * スナップショットがあるか。ed_modify は
     * EM_GETMODIFY の変更フラグ (利用者の編集と
     * EM_REPLACESEL と EM_UNDO で立ち、WM_SETTEXT
     * では立たず 0 に戻る)。ed_pw はパスワード文字
     * (0 = 伏せ字にしない)。コンボの編集部も同じ
     * フィールドを使う。 */
    char ed_undo[512];
    int ed_undo_caret, ed_undo_lo, ed_undo_hi;
    int ed_canundo;
    int ed_modify;
    uint32_t ed_pw;
    /* ダイアログ窓 (段階 9): DialogBox 系で作られた
     * 窓。wndproc には DlgProc が入る。背景はホストが
     * 塗り、WM_PAINT は DlgProc へ届けない。 */
    int is_dlg;
    /* 有効/無効 (段階 8): EnableWindow の状態。作成時は
     * WS_DISABLED が無ければ 1。無効な窓は入力を受け
     * ず、ホスト実装コントロールは淡く描かれる。 */
    int enabled;
    /* スクロールバーの状態 (段階 8、コントロールの
     * ときだけ意味を持つ)。範囲の既定は実物と同じ
     * 0..100、位置 0。sb_page は SetScrollInfo の
     * SIF_PAGE で入るページ量 (0 = 無し)。 */
    int sb_min, sb_max, sb_pos, sb_page;
    /* DC の状態 (窓ごとに 1 つ)。 */
    uint32_t text_color, bk_color;
    uint64_t pen, brush;
    uint64_t font;   /* 選択中のフォント (0 = 既定、段階 6) */
    int32_t cur_x, cur_y;
    /* 重なり順のキー (段階 6): 作成連番。同じトップ
     * レベル窓の中では大きい方が手前。 */
    uint32_t seq;
} pe_window;

typedef struct {
    int used;
    int kind; /* 1 = ペン、2 = ブラシ、3 = フォント */
    uint32_t color;
    uint32_t width;
    /* フォント (kind 3、段階 6): em サイズと太字。 */
    int32_t px;
    int bold;
    /* フォントの装飾 (段階 12): 下線と取消線。
     * 斜体は段階 14 で AA 描画パスの合成斜体として
     * 反映する (pe.h の段階 14 の項)。 */
    int underline;
    int strike;
    int italic;
} pe_gobj;

typedef struct {
    uint64_t hwnd;
    uint32_t msg;
    uint64_t wp, lp;
    uint32_t ch; /* KEYDOWN と対の文字 (TranslateMessage 用) */
} pe_msg;

/* 止まっている API の WndProc 呼び出し列。 */
#define PE_CALL_DISPATCH 1 /* DispatchMessage / SendMessage */
#define PE_CALL_CREATE 2   /* CreateWindow: NCCREATE → CREATE */
#define PE_CALL_DESTROY 3  /* DestroyWindow / DefWindowProc */
#define PE_CALL_UPDATE 4   /* UpdateWindow の WM_PAINT */
#define PE_CALL_DIALOG 5   /* モーダルダイアログの DlgProc 配送 */
#define PE_CALL_DLGINIT 6  /* モードレスダイアログの WM_INITDIALOG */
#define PE_CALL_MEASURE 7  /* 作成時の WM_MEASUREITEM (段階 14) */
#define PE_CALL_DRAWITEM 8 /* WM_DRAWITEM の連鎖 (段階 14) */
#define PE_CALL_MENU_MEASURE 9 /* メニュー項目の測定連鎖 (段階 15) */
#define PE_CALL_MEASURE_ITEM 11 /* 項目ごとの測定連鎖 (段階 16) */
typedef struct {
    int api;
    uint64_t wndproc;
    uint64_t hwnd;
    uint32_t msg;        /* いま届けているメッセージ */
    uint64_t wp, lp;
    uint64_t preset;     /* 完了時の戻り値 (DISPATCH 以外) */
    int stage;           /* CREATE の段: 0=NCCREATE, 1=CREATE */
} pe_call;

typedef struct {
    int active;
    int filled;
    uint64_t out_ptr;
    uint64_t result;
} pe_wait;

static pe_class g_classes[PE_MAX_CLASSES];
static pe_window g_windows[PE_MAX_WINDOWS];
static pe_gobj g_gobjs[PE_MAX_GOBJECTS];
/* トップレベル窓の重なり順 (段階 6)。添字 0 が一番奥、
 * 末尾が一番手前。スロット番号を保持する。 */
static int g_zorder[PE_MAX_WINDOWS];
static int g_z_len;
static uint32_t g_win_seq;
/* カーソル (段階 6): 現在のハンドルと、標準カーソルの
 * ハンドル表。形状は pe_gui_cursor_shape が返す。 */
#define PE_CURSOR_BASE 0xA000
static uint64_t g_cursor_cur; /* 0 = 既定 (矢印) */
/* LISTBOX のダブルクリック判定 (段階 6)。 */
static int g_lb_click_slot;
static int g_lb_click_idx;
static uint32_t g_lb_click_tick;
/* スクロールバーのつまみドラッグ (段階 8)。ドラッグ中は
 * g_sb_drag がその窓スロット、g_sb_drag_c0 が開始時の
 * マウス座標 (軸方向)、g_sb_drag_off0 が開始時のつまみ
 * 開始位置、g_sb_drag_pos が最後に通知した位置。 */
static int g_sb_drag = -1;
static int32_t g_sb_drag_c0;
static int32_t g_sb_drag_off0;
static int g_sb_drag_pos;
/* タイマー (段階 7)。WM_TIMER は gui_try_message が
 * 期限の来たものを合成する。時刻源は pe_io.tick_ms
 * (実機では RTC 秒 ×1000 なので分解能は 1 秒)。
 * win は所有窓のスロット (-1 = 窓なし、proc 必須)。 */
#define PE_MAX_TIMERS 8
typedef struct {
    int used;
    int win;
    uint64_t id;
    uint32_t elapse;
    uint32_t next; /* 次に期限が来る tick (ms) */
    uint64_t proc; /* TIMERPROC (0 = 窓へ WM_TIMER) */
} pe_timer;
static pe_timer g_timers[PE_MAX_TIMERS];
static uint32_t g_timer_seq; /* 窓なし/自動採番の連番 */
/* クリップボード (段階 7、段階 12 で CF_UNICODETEXT
 * 追加)。ホスト側のバッファに保持し、内容は同じ起動
 * 中のゲストを跨いで残る (実物のシステムクリップ
 * ボードと同じ考え方)。開いている間だけ
 * SetClipboardData / EmptyClipboard ができる。内部の
 * 保持形式はこの層の文字列と同じバイト列 (UTF-8) で、
 * CF_UNICODETEXT との間は UTF-16LE と相互変換する
 * (クリップボードの変換提供と同じ)。変換できない
 * 入力 (不正な UTF-8 / UTF-16) は '?' になる。 */
#define PE_CLIP_CAP 1024
static char g_clip_text[PE_CLIP_CAP];
static int g_clip_has;
static int g_clip_open;
static int g_clip_owner; /* 開いた窓スロット (-1 = 無し) */
/* CF_UNICODETEXT 取得時の変換作業領域。 */
static uint16_t g_clip_u16[PE_CLIP_CAP + 2];
/* CF_DIB / CF_DIBV5 の保持 (段階 15)。デバイス非依存
 * ビットマップはバイト列そのものなので、ヘッダを
 * 検証して丸ごと保持する。g_clip_dib_fmt は保持した
 * 形式 (0 = 無し、CF_DIB / CF_DIBV5)。テキストとは
 * 独立に持てる (実物と同じく、1 つのクリップボード
 * に複数形式が共存する)。上限 1 MiB。 */
#define PE_CLIP_DIB_CAP (1024u * 1024u)
static uint8_t g_clip_dib[PE_CLIP_DIB_CAP];
static size_t g_clip_dib_len;
static uint32_t g_clip_dib_fmt;
/* CF_BITMAP の保持 (段階 16)。この層の BITMAP 形式は
 * 32 バイトのヘッダ + ビット列という検証可能な
 * バイト表現で交換する (レイアウトは pe.h に明記)。
 * 保持はヘッダ + ビット列の連結で、bmBits は取得時に
 * コピーの直後を指すよう付け替える。DIB とは独立に
 * 持てる。上限は DIB と同じ 1 MiB。 */
#define PE_CLIP_BMP_HDR 32u
static uint8_t g_clip_bmp[PE_CLIP_DIB_CAP];
static size_t g_clip_bmp_len;
static int g_clip_has_bmp;

/* 現在の tick (ms)。時刻源が無い文脈では 0。 */
static uint32_t pe_now(void) {
    return (g_pe_io.tick_ms != NULL) ? g_pe_io.tick_ms() : 0;
}

/* 窓が消えるとき、その窓のタイマーを止める。 */
static void timer_kill_window(int slot) {
    for (int i = 0; i < PE_MAX_TIMERS; i++) {
        if (g_timers[i].used && g_timers[i].win == slot) {
            g_timers[i].used = 0;
        }
    }
}
static pe_msg g_queue[PE_MSGQ_LEN];
static int g_q_head, g_q_len;
static int g_quit_set;
static uint32_t g_quit_code;
static int g_active_win; /* 入力先の窓スロット (-1 = 無し) */
static int g_focus_win;  /* キー入力の宛先スロット (-1 = 無し) */
static int g_press_win;  /* 押下中のボタンのスロット (-1 = 無し) */
static int32_t g_mouse_x, g_mouse_y;
static uint32_t g_mouse_buttons;
/* MessageBoxA のモーダル状態 (段階 4)。箱はサーフェス
 * 中央に固定寸法で描く。ボタン矩形は box から決まる。 */
#define PE_MB_W 340
#define PE_MB_H 150
#define PE_MB_BTN_W 88
#define PE_MB_BTN_H 26
typedef struct {
    int active;
    int done;
    int result; /* IDOK = 1 / IDCANCEL = 2 */
    int has_cancel;
    int armed;  /* 押下中のボタン: 1 = OK、2 = Cancel */
    int32_t x, y;
    char text[128];
    char caption[64];
} pe_msgbox;
static pe_msgbox g_msgbox;
static pe_menu g_menus[PE_MAX_MENUS];

/* 開いているポップアップメニュー (段階 5)。バーの
 * ドロップダウンと TrackPopupMenu で共用する。階層は
 * 段階 13 で 8 段まで (ポップアップ 8 枚まで同時に
 * 開ける)。上限を超えるサブメニューは開かず、最後の
 * エラーに 87 が残る (可視的な失敗)。 */
#define PE_POPUP_LEVELS 8
typedef struct {
    int menu; /* 表示中のメニュースロット */
    int32_t x, y;
    uint32_t w, h;
    int hot;  /* 強調中の項目 (-1 = 無し) */
    /* オーナードロー描画待ちの印 (段階 15)。ビットは
     * 項目インデックス。od_mask は DRAWENTIRE 待ち、
     * od_sel_mask は選択変化 (ODA_SELECT) 待ち。
     * 描画・入力文脈ではゲストを呼べないため印だけ
     * 立て、配送は pe_gui_popup_take / pe_gui_wait_take /
     * dlg_try_deliver の境界で行う。 */
    uint32_t od_mask;
    uint32_t od_sel_mask;
} pe_popup_level;
typedef struct {
    int open;
    int n; /* 開いている階層数 */
    pe_popup_level lv[PE_POPUP_LEVELS];
    int owner;   /* WM_COMMAND の宛先窓スロット */
    int bar_win; /* バーから開いた窓 (-1 = TrackPopupMenu) */
    int bar_item; /* バーの項目番号 (バー経由のとき) */
    int track;   /* TrackPopupMenu の待ち */
    uint32_t track_flags;
    int done;
    int32_t result; /* TrackPopupMenu の結果 */
} pe_popup;
static pe_popup g_popup;

/* 開いている COMBOBOX のドロップ一覧 (段階 10)。
 * 同時に 1 つだけ。座標はサーフェス絶対座標で、
 * 描画と入力の扱いはポップアップメニューと同じ
 * 流儀 (ホストが直接描き、入力を独占する)。 */
typedef struct {
    int open;
    int win;   /* コンボ窓のスロット */
    int hot;   /* 強調中の項目 (-1 = 無し) */
    int press; /* 押下が始まった行 (-1 = 無し) */
    int32_t x, y;
    uint32_t w, h;
    /* オーナードローのドロップ一覧 (段階 16): 描画
     * 依頼待ちの項目ビット。od_mask は DRAWENTIRE、
     * od_sel_mask は強調 (hot) の変化。ホストは枠と
     * 地だけ描き、項目は印を立ててゲストへ戻れる
     * 境界で WM_DRAWITEM を届ける。 */
    uint32_t od_mask;
    uint32_t od_sel_mask;
} pe_cbdrop;
static pe_cbdrop g_cbdrop;

/* 共通ファイルダイアログの状態 (段階 5)。MessageBox と
 * 同じモーダル方式で、箱はサーフェス中央に固定寸法。 */
#define PE_FD_W 440
#define PE_FD_H 330
#define PE_FD_ROWS 9
#define PE_FD_MAX_ENTRIES 128
typedef struct {
    int is_dir;
    char name[64];
} pe_fd_entry;
typedef struct {
    int active;
    int done;
    int result; /* 1 = OK、0 = キャンセル */
    int save;
    char title[48];
    uint64_t ofn_ptr;  /* ゲストの OPENFILENAMEA */
    uint64_t file_ptr; /* lpstrFile のゲストアドレス */
    uint32_t file_cap; /* nMaxFile */
    int32_t x, y;
    char dir[128];     /* 現在の接頭辞 ("" = ルート、
                          それ以外は '/' 終端) */
    char pattern[32];  /* フィルタのパターン */
    char defext[8];    /* lpstrDefExt ("." 無し) */
    char name[128];    /* 名前欄の文字列 */
    int sel;           /* 一覧の選択項目 (-1 = 無し) */
    int top;           /* 一覧の表示先頭 */
    int n_entries;
    pe_fd_entry entries[PE_FD_MAX_ENTRIES];
    char chosen[192];  /* 確定したパス (take 用) */
    /* 段階 11: フラグ、複数選択、上書き確認。
     * flags は OPENFILENAMEA の Flags そのもの。
     * multi は Open + OFN_ALLOWMULTISELECT のとき 1
     * で、marked が項目ごとの選択印。chosen_multi は
     * 複数選択の確定結果 (「ディレクトリ NUL 名前
     * NUL ... NUL NUL」形式、chosen_len バイト)。
     * prompt は上書き確認の小箱が出ている間 1。 */
    uint32_t flags;
    int multi;
    uint8_t marked[PE_FD_MAX_ENTRIES];
    char chosen_multi[1024];
    uint32_t chosen_len;
    int prompt;
} pe_filedlg;
static pe_filedlg g_filedlg;

/* CommDlgExtendedError の値 (段階 11)。この層で
 * 設定するのはバッファ不足 FNERR_BUFFERTOOSMALL
 * だけ。ダイアログを開くたびと pe_gui_reset で 0。 */
#define FNERR_BUFFERTOOSMALL 0x3003u
static uint32_t g_cdlg_err;

/* OPENFILENAMEA の Flags (段階 11 で読む分)。 */
#define OFN_OVERWRITEPROMPT 0x00000002u
#define OFN_ALLOWMULTISELECT 0x00000200u
#define OFN_PATHMUSTEXIST 0x00000800u
#define OFN_FILEMUSTEXIST 0x00001000u
#define OFN_EXPLORER 0x00080000u

/* ダイアログ (段階 9): テンプレートで作られた窓の
 * 登録簿。モーダル (DialogBox 系) は待ちの間、入力と
 * 通知の配送をこの登録が司る。モーダルの入れ子は
 * g_dlg_mstack (末尾が最も内側) で数える。 */
typedef struct {
    int used;
    int win;        /* ダイアログ窓のスロット */
    uint64_t proc;  /* DlgProc */
    int modal;      /* DialogBox 系なら 1 */
    int started;    /* WM_INITDIALOG を配送済みか */
    int ended;      /* EndDialog 済み、または窓が消えた */
    int64_t result; /* EndDialog の値 */
    /* 既定プッシュボタン (段階 10): DM_SETDEFID で
     * 指定された ID。defid_set が 0 の間は未指定で、
     * Enter は BS_DEFPUSHBUTTON の子を探す。 */
    int defid;
    int defid_set;
    /* オーナードロー子の測定連鎖 (段階 14):
     * WM_INITDIALOG の前に WM_MEASUREITEM を届ける
     * 子のスロット列。measure_pos が次に測る位置。
     * init_wp / init_lp は測定が終わったら届ける
     * WM_INITDIALOG の引数 (フォーカス子と初期化
     * パラメータ)。 */
    int measure_slots[PE_DLG_MAX_ITEMS];
    int measure_len;
    int measure_pos;
    uint64_t init_wp;
    uint64_t init_lp;
} pe_dialog;
static pe_dialog g_dlgs[PE_DLG_MAX];
static int g_dlg_mstack[PE_DLG_MAX];
static int g_dlg_mlen;

static pe_call g_calls[PE_CALL_DEPTH];
static int g_call_len;
/* オーナードローの描画連鎖 (段階 14): 配送中は
 * g_od_active、完了後の戻り先は g_od_ctx
 * (OD_CTX_RET = 止まっていた API の戻り値で確定、
 * OD_CTX_DIALOGBOX = モーダル待ちへ戻る)。
 * g_od_slot / g_od_idx はいま届けている項目
 * (idx -1 は空の一覧の DRAWENTIRE)。 */
#define OD_CTX_RET 0
#define OD_CTX_DIALOGBOX 1
#define OD_CTX_POPUPMENU 2 /* TrackPopupMenu の待ちへ戻る (段階 15) */
#define OD_CTX_WAIT 3      /* メッセージ待ちへ戻る (段階 15) */
static int g_od_active;
static int g_od_ctx;
static int g_od_slot;
static int g_od_idx;
static int g_od_subtree; /* 連鎖の対象系統 (-1 = 全部) */
/* 項目ごとの測定連鎖 (段階 16): OWNERDRAWVARIABLE の
 * 項目が追加・挿入されるたびに、WM_MEASUREITEM を
 * 項目単位で届ける。g_cm_active の間は連鎖の最中。
 * g_cm_slot / g_cm_idx はいま測っている項目。 */
static int g_cm_active;
static int g_cm_ctx;
static int g_cm_subtree;
static int g_cm_slot;
static int g_cm_idx;
/* マウス入力の処理中だけ立つ印 (段階 16):
 * WS_EX_NOACTIVATE の系統へのクリックでは、
 * アクティブ化とフォーカス移動を抑止する。 */
static int g_noact_input;
/* od_find_work が見つけた作業の種別 (段階 16):
 * 0 = 窓の一覧項目 (または空の一覧)、1 = コンボの
 * 表示部、2 = 開いているドロップ一覧の項目。
 * 現在配送中の種別は g_od_kind に保持する。 */
static int g_od_work_kind;
static int g_od_kind;
/* メニューのオーナードロー (段階 15)。g_od_menu が
 * 立っている間、現在の DRAWITEM 連鎖はコントロール
 * ではなくメニュー項目のもの。g_od_menu_level は
 * ポップアップの階層 (-1 = メニューバーの項目)。 */
static int g_od_menu;
static int g_od_menu_level;
/* メニュー項目の測定連鎖 (段階 15)。未測定の
 * MF_OWNERDRAW 項目を (メニュー, 項目) の列に集め、
 * PE_CALL_MENU_MEASURE で 1 件ずつ WM_MEASUREITEM を
 * 所有者へ届ける。mm_post が 1 のとき、連鎖の完了で
 * TrackPopupMenu のポップアップを開く (測定を
 * ポップアップ表示より先に済ませるため)。 */
static int g_mm_active;
static int g_mm_owner; /* 所有者窓のスロット */
static uint64_t g_mm_preset;
static int g_mm_post;
static int g_mm_track_menu;
static int32_t g_mm_track_x;
static int32_t g_mm_track_y;
static uint32_t g_mm_track_flags;
static uint8_t g_mm_items[PE_MAX_MENUS * PE_MENU_MAX_ITEMS];
static int g_mm_len;
static int g_mm_pos;
static uint64_t g_menu_measure_ptr; /* ゲストヒープ上の構造体 */
static uint64_t g_menu_draw_ptr;
/* ポップアップ項目の描画先 DC。窓テーブルの外にある
 * 疑似窓で、DRAWITEMSTRUCT の hDC として
 * PE_HDC_MENU を返す。座標は開いている階層の矩形に
 * 合わせ、項目の描画はポップアップと同じく遮蔽なし
 * (最前面) で行う。 */
#define PE_HDC_MENU (PE_HDC_BASE + PE_MAX_WINDOWS)
static pe_window g_menu_dc_win;
/* ドロップ一覧の項目の描画先 DC (段階 16)。メニュー
 * DC と同じ流儀の疑似窓で、座標は開いているドロップ
 * 一覧の矩形に合わせる。 */
#define PE_HDC_DROP (PE_HDC_BASE + PE_MAX_WINDOWS + 1)
static pe_window g_drop_dc_win;
static int win_slot_of(const pe_window *w); /* 定義は dc_window の隣 */
static pe_wait g_waits[PE_WAIT_DEPTH];
static int g_wait_len;
static int g_yield; /* PE_GUI_Y_* */
static uint64_t g_final_result;
/* 最後に取り出した WM_KEYDOWN と対の文字
 * (TranslateMessage が WM_CHAR を作るために保持する)。 */
static uint64_t g_last_key_vk;
static uint32_t g_last_key_ch;

static void pe_gui_reset(void) {
    memset(g_classes, 0, sizeof(g_classes));
    memset(g_windows, 0, sizeof(g_windows));
    memset(g_gobjs, 0, sizeof(g_gobjs));
    g_q_head = 0;
    g_q_len = 0;
    g_quit_set = 0;
    g_quit_code = 0;
    g_active_win = -1;
    g_focus_win = -1;
    g_press_win = -1;
    memset(&g_msgbox, 0, sizeof(g_msgbox));
    memset(g_menus, 0, sizeof(g_menus));
    memset(&g_popup, 0, sizeof(g_popup));
    memset(&g_filedlg, 0, sizeof(g_filedlg));
    g_cdlg_err = 0;
    memset(g_dlgs, 0, sizeof(g_dlgs));
    g_dlg_mlen = 0;
    memset(&g_cbdrop, 0, sizeof(g_cbdrop));
    g_cbdrop.win = -1;
    g_mouse_x = 0;
    g_mouse_y = 0;
    g_mouse_buttons = 0;
    g_call_len = 0;
    g_od_active = 0;
    g_od_ctx = OD_CTX_RET;
    g_od_slot = -1;
    g_od_idx = -1;
    g_od_subtree = -1;
    g_od_menu = 0;
    g_od_menu_level = -1;
    g_mm_active = 0;
    g_mm_len = 0;
    g_mm_pos = 0;
    g_mm_post = 0;
    g_menu_measure_ptr = 0;
    g_menu_draw_ptr = 0;
    memset(&g_menu_dc_win, 0, sizeof(g_menu_dc_win));
    g_menu_dc_win.used = 1;
    g_menu_dc_win.menu = -1;
    g_menu_dc_win.parent = -1;
    memset(&g_drop_dc_win, 0, sizeof(g_drop_dc_win));
    g_drop_dc_win.used = 1;
    g_drop_dc_win.menu = -1;
    g_drop_dc_win.parent = -1;
    g_cm_active = 0;
    g_cm_slot = -1;
    g_cm_idx = -1;
    g_od_kind = 0;
    g_wait_len = 0;
    g_yield = PE_GUI_Y_NONE;
    g_final_result = 0;
    g_last_key_vk = 0;
    g_last_key_ch = 0;
    g_z_len = 0;
    g_win_seq = 0;
    g_cursor_cur = 0;
    g_lb_click_slot = -1;
    g_lb_click_idx = -1;
    g_lb_click_tick = 0;
    g_sb_drag = -1;
    memset(g_timers, 0, sizeof(g_timers));
    g_timer_seq = 0;
    /* クリップボードの内容は起動中は残す (ゲストを
     * 跨ぐ)。開いたままの状態だけ畳む。 */
    g_clip_open = 0;
    g_clip_owner = -1;
}

/* ---- 受け渡し手順 (pe.h の契約) ---- */

int pe_gui_pending(void) {
    return g_yield;
}

void pe_gui_clear_pending(void) {
    if (g_yield == PE_GUI_Y_WAIT && g_wait_len > 0 &&
        g_waits[g_wait_len - 1].filled) {
        g_wait_len--;
    }
    g_yield = PE_GUI_Y_NONE;
    /* 保留はランナーが消費した。ゲート側の yield
     * フラグも落とす: ダイアログ通知のようにランナー
     * 文脈で積まれた呼び出し (call_push) はゲートの
     * yield を経ないので、フラグが残ったままだと
     * 再開した DlgProc の最初の (完了する) 呼び出しで
     * ゲートが誤って yield してしまう。 */
    gui_yield_pending = 0;
}

int pe_gui_call_depth(void) {
    return g_call_len;
}

/* 現在動いているコールバック連鎖 (メニューの測定・
 * 描画) が、完了時にどのモーダル待ちへ戻るかを返す
 * (段階 15)。TrackPopupMenu はポップアップを開く
 * 前に測定連鎖を挟むため、待ちの本人のゲート
 * フレームは連鎖の yield で上書きされてしまう。
 * ランナーは連鎖の開始時点でこの戻り先を見て、
 * 本人のフレームを先に保存しておく。 */
int pe_gui_chain_modal(void) {
    if (g_mm_active) {
        return g_mm_post ? PE_GUI_Y_POPUPMENU : 0;
    }
    if (g_od_active && g_od_menu) {
        if (g_od_ctx == OD_CTX_POPUPMENU) {
            return PE_GUI_Y_POPUPMENU;
        }
        if (g_od_ctx == OD_CTX_WAIT) {
            return PE_GUI_Y_WAIT;
        }
    }
    return 0;
}

void pe_gui_call(uint64_t *wndproc, uint64_t args[4]) {
    if (g_call_len <= 0) {
        *wndproc = 0;
        args[0] = args[1] = args[2] = args[3] = 0;
        return;
    }
    const pe_call *c = &g_calls[g_call_len - 1];
    *wndproc = c->wndproc;
    args[0] = c->hwnd;
    args[1] = c->msg;
    args[2] = c->wp;
    args[3] = c->lp;
}

uint64_t pe_gui_final_result(void) {
    return g_final_result;
}

/* 窓スロットとハンドルの相互変換。 */
static int win_index(uint64_t hwnd) {
    if (hwnd < PE_HWND_BASE ||
        hwnd >= PE_HWND_BASE + PE_MAX_WINDOWS) {
        return -1;
    }
    int i = (int)(hwnd - PE_HWND_BASE);
    return g_windows[i].used ? i : -1;
}

static uint64_t win_hwnd(int i) {
    return PE_HWND_BASE + (uint64_t)i;
}

/* 窓とその祖先がすべて有効か (段階 8)。無効な祖先を
 * 持つ子窓も入力を受けない (実物と同じ)。 */
static int win_chain_enabled(int slot) {
    int s = slot;
    int guard = 0;
    while (s >= 0 && g_windows[s].used && guard++ < PE_MAX_WINDOWS) {
        if (!g_windows[s].enabled) {
            return 0;
        }
        s = g_windows[s].parent;
    }
    return 1;
}

/* 窓とその祖先がすべて見えているか (段階 8、
 * IsWindowVisible の実物の意味)。 */
static int win_chain_visible(int slot) {
    int s = slot;
    int guard = 0;
    while (s >= 0 && g_windows[s].used && guard++ < PE_MAX_WINDOWS) {
        if (!g_windows[s].visible) {
            return 0;
        }
        s = g_windows[s].parent;
    }
    return 1;
}

/* 描画フック (無ければ NULL = 描画できない文脈)。 */
static const compat_ext_io *gui_ext(void) {
    if (g_pe_io.io == NULL) {
        return NULL;
    }
    return g_pe_io.io->ext;
}

/* ---- 重なり合成 (段階 6) ----
 *
 * 描画の順序キーは (所属トップレベル窓の重なり位置、
 * 作成連番)。窓より手前の窓は、その矩形の分だけ描画を
 * 遮る (遮蔽クリップ)。バッキングストアは持たないので、
 * 手前の窓が閉じて露出した部分は持ち主を dirty にして
 * WM_PAINT で描き直させる。 */

/* 窓スロットのトップレベル祖先を返す。 */
static int win_top_of(int slot) {
    int s = slot;
    int guard = 0;
    while (s >= 0 && g_windows[s].used &&
           g_windows[s].parent >= 0 &&
           guard++ < PE_MAX_WINDOWS) {
        s = g_windows[s].parent;
    }
    return s;
}

/* 重なり順での位置 (大きいほど手前)。表に無ければ -1。 */
static int z_pos_of(int top_slot) {
    for (int i = 0; i < g_z_len; i++) {
        if (g_zorder[i] == top_slot) {
            return i;
        }
    }
    return -1;
}

/* 最前面バンド (段階 16): WS_EX_TOPMOST を持つトップ
 * レベル窓は、持たない窓より常に手前に来る。g_zorder
 * は [通常バンド..., 最前面バンド...] の不変を保ち、
 * バンド内では従来どおりの順序付けをする。子窓には
 * 効かない (実物と同じ)。 */
static int win_topmost(int slot) {
    return slot >= 0 && g_windows[slot].used &&
           g_windows[slot].parent < 0 &&
           (g_windows[slot].ex_style & WS_EX_TOPMOST) != 0;
}

/* バンドの先頭位置 (一番奥)。topmost が真なら最初の
 * 最前面窓の位置、偽なら 0。 */
static int z_band_lo(int topmost) {
    if (!topmost) {
        return 0;
    }
    for (int i = 0; i < g_z_len; i++) {
        if (win_topmost(g_zorder[i])) {
            return i;
        }
    }
    return g_z_len;
}

/* バンドの末尾の次 (一番手前の次)。topmost が真なら
 * 表の末尾、偽なら最初の最前面窓の位置。 */
static int z_band_hi(int topmost) {
    return topmost ? g_z_len : z_band_lo(1);
}

/* 表に無い窓を位置 pos へ差し込む。 */
static void z_insert_at(int slot, int pos) {
    if (g_z_len >= PE_MAX_WINDOWS) {
        return;
    }
    if (pos < 0) {
        pos = 0;
    }
    if (pos > g_z_len) {
        pos = g_z_len;
    }
    memmove(&g_zorder[pos + 1], &g_zorder[pos],
            (size_t)(g_z_len - pos) * sizeof(int));
    g_zorder[pos] = slot;
    g_z_len++;
}

/* u が w より手前にあって w の描画を遮るか。 */
static int win_occludes(int u, int w) {
    if (u == w || u < 0 || w < 0 || !g_windows[u].used ||
        !g_windows[u].visible) {
        return 0;
    }
    int pu = z_pos_of(win_top_of(u));
    int pw = z_pos_of(win_top_of(w));
    if (pu != pw) {
        return pu > pw;
    }
    return g_windows[u].seq > g_windows[w].seq;
}

static void z_remove(int slot);

/* トップレベル窓を重なり順へ入れる (所属バンドの
 * 手前に置く。段階 16 でバンド対応)。 */
static void z_add_front(int slot) {
    z_remove(slot);
    z_insert_at(slot, z_band_hi(win_topmost(slot)));
}

static void z_remove(int slot) {
    for (int i = 0; i < g_z_len; i++) {
        if (g_zorder[i] == slot) {
            memmove(&g_zorder[i], &g_zorder[i + 1],
                    (size_t)(g_z_len - i - 1) * sizeof(int));
            g_z_len--;
            return;
        }
    }
}

/* トップレベル窓とその子孫を全部 dirty にする。 */
static void win_mark_dirty_tree(int slot) {
    if (slot < 0 || !g_windows[slot].used) {
        return;
    }
    g_windows[slot].dirty = 1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used && g_windows[i].parent == slot) {
            win_mark_dirty_tree(i);
        }
    }
}

/* トップレベル窓を所属バンドの一番手前へ上げる
 * (段階 16: 最前面バンドは越えない)。位置が変わった
 * ら、いままで隠れていた部分を描き直させる (dirty)。 */
static void z_raise(int slot) {
    int top = win_top_of(slot);
    if (top < 0 ||
        z_pos_of(top) == z_band_hi(win_topmost(top)) - 1) {
        return;
    }
    z_add_front(top);
    win_mark_dirty_tree(top);
}

/* 絶対座標の矩形を、手前の窓に遮られた分を除いて塗る
 * (行ごとに区間を引き算する)。occ_from は遮蔽判定の
 * 基準窓スロット (この窓より手前の窓が遮る)。 */
static void fill_abs_clipped(int32_t ax, int32_t ay, uint32_t fw,
                             uint32_t fh, uint32_t color,
                             int occ_from) {
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL || fw == 0 || fh == 0) {
        return;
    }
    int32_t ax2 = ax + (int32_t)fw;
    int32_t ay2 = ay + (int32_t)fh;
    for (int32_t ry = ay; ry < ay2; ry++) {
        int32_t segs[PE_MAX_WINDOWS + 1][2];
        int32_t out[PE_MAX_WINDOWS + 1][2];
        int nseg = 1;
        segs[0][0] = ax;
        segs[0][1] = ax2;
        for (int u = 0; u < PE_MAX_WINDOWS && nseg > 0; u++) {
            if (!win_occludes(u, occ_from)) {
                continue;
            }
            pe_window *o = &g_windows[u];
            if (ry < o->y || ry >= o->y + (int32_t)o->h) {
                continue;
            }
            int32_t ox0 = o->x;
            int32_t ox1 = o->x + (int32_t)o->w;
            int nout = 0;
            for (int s = 0; s < nseg; s++) {
                int32_t a = segs[s][0], b = segs[s][1];
                if (ox1 <= a || ox0 >= b) {
                    out[nout][0] = a;
                    out[nout][1] = b;
                    nout++;
                    continue;
                }
                if (ox0 > a) {
                    out[nout][0] = a;
                    out[nout][1] = ox0;
                    nout++;
                }
                if (ox1 < b) {
                    out[nout][0] = ox1;
                    out[nout][1] = b;
                    nout++;
                }
            }
            memcpy(segs, out, sizeof(segs));
            nseg = nout;
        }
        for (int s = 0; s < nseg; s++) {
            if (segs[s][1] > segs[s][0]) {
                e->fb_fill((uint32_t)segs[s][0], (uint32_t)ry,
                           (uint32_t)(segs[s][1] - segs[s][0]), 1,
                           color);
            }
        }
    }
}

/* 窓のクライアント矩形で切り取って塗る。成功 0。
 * 手前の窓と重なる場合は遮蔽クリップする。重なりが
 * 無ければ従来どおり 1 回で塗る。 */
static int gui_fill(pe_window *w, int32_t x, int32_t y, uint32_t fw,
                    uint32_t fh, uint32_t color) {
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return -1;
    }
    int32_t x2 = x + (int32_t)fw;
    int32_t y2 = y + (int32_t)fh;
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (x2 > (int32_t)w->w) {
        x2 = (int32_t)w->w;
    }
    if (y2 > (int32_t)w->h) {
        y2 = (int32_t)w->h;
    }
    if (x2 <= x || y2 <= y) {
        return 0;
    }
    int wi = win_slot_of(w);
    int32_t ax = w->x + x, ay = w->y + y;
    int32_t ax2 = w->x + x2, ay2 = w->y + y2;
    int overlapped = 0;
    for (int u = 0; u < PE_MAX_WINDOWS; u++) {
        if (!win_occludes(u, wi)) {
            continue;
        }
        pe_window *o = &g_windows[u];
        if (o->x < ax2 && o->x + (int32_t)o->w > ax &&
            o->y < ay2 && o->y + (int32_t)o->h > ay) {
            overlapped = 1;
            break;
        }
    }
    if (!overlapped) {
        return e->fb_fill((uint32_t)ax, (uint32_t)ay,
                          (uint32_t)(ax2 - ax),
                          (uint32_t)(ay2 - ay), color);
    }
    fill_abs_clipped(ax, ay, (uint32_t)(ax2 - ax),
                     (uint32_t)(ay2 - ay), color, wi);
    return 0;
}

static void ctrl_paint_slot(int i);

/* EDIT の複数行対応 (段階 7) の前方宣言。本体は
 * edit_key の前にある。 */
#define PE_EDIT_ROW_H 20
static int edit_is_multiline(const pe_window *w);
static int edit_rows(const pe_window *w);
static int edit_line_count(const pe_window *w);
static int edit_line_start(const pe_window *w, int line);
static void edit_caret_line_col(const pe_window *w, int *line,
                                int *col);
static void edit_fix_sel(pe_window *w);

/* ダイアログ (段階 9) の前方宣言。本体は WndProc
 * 呼び出しの状態機械の後にある。 */
static int win_in_subtree(int v, int anc);
static int class_find(const char *name);
static int sys_class_kind(const char *name);
static void dlg_paint(int slot);
static int dlg_by_win(int slot);
static int dlg_by_hwnd(uint64_t hwnd);
static void dlg_on_win_free(int slot);
static int dlg_first_focus(int dlg_slot);
static void dlg_close(int di);
static int dlg_try_deliver(int di);
static int dlg_push_init_step(int di);

/* メニューのオーナードロー (段階 15) の前方宣言。
 * 本体はオーナードローの状態機械の隣にある。 */
static int menu_od_start_next(uint64_t preset, int ctx);
/* 段階 16 の前方宣言 (項目の測定・待ち配送)。 */
static int od_measure_start_next(uint64_t preset, int ctx);
static int od_start_next(uint64_t preset, int ctx);
static int od_wait_work_pending(void);
static uint64_t win_hdc(int i);

/* 遮った窓 u へ被害を知らせる: コントロールはその場で
 * 描き直し、アプリ窓は dirty にして WM_PAINT を待つ。 */
static void occluder_damage(int u) {
    if (g_windows[u].ctrl != PE_CTRL_NONE) {
        ctrl_paint_slot(u);
    } else {
        g_windows[u].dirty = 1;
    }
}

/* 文字列を遮蔽を考えて描く (段階 6)。セルは fb_text の
 * 実寸 (送り 12px、グリフ高 14px)。完全に隠れた文字は
 * 描かず、半分隠れた文字は描いたうえで遮った窓へ被害
 * を伝える。1 文字でも描いたら 1 を返す。 */
static int gui_text(pe_window *w, int32_t x, int32_t y,
                    const char *s, uint32_t color) {
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_text == NULL) {
        return 0;
    }
    const int32_t cell_w = 12, cell_h = 14;
    int wi = win_slot_of(w);
    int drawn = 0;
    for (size_t i = 0; s[i] != '\0'; i++) {
        int32_t cx = x + (int32_t)i * cell_w;
        if (cx + cell_w <= 0 || cx >= (int32_t)w->w ||
            y + cell_h <= 0 || y >= (int32_t)w->h) {
            continue;
        }
        int32_t ax = w->x + cx, ay = w->y + y;
        int32_t ax2 = ax + cell_w, ay2 = ay + cell_h;
        int full = 0;
        for (int u = 0; u < PE_MAX_WINDOWS; u++) {
            if (!win_occludes(u, wi)) {
                continue;
            }
            pe_window *o = &g_windows[u];
            if (o->x < ax2 && o->x + (int32_t)o->w > ax &&
                o->y < ay2 && o->y + (int32_t)o->h > ay) {
                if (o->x <= ax &&
                    o->x + (int32_t)o->w >= ax2 &&
                    o->y <= ay &&
                    o->y + (int32_t)o->h >= ay2) {
                    full = 1;
                } else {
                    occluder_damage(u);
                }
            }
        }
        if (full) {
            continue;
        }
        char one[2] = {s[i], '\0'};
        if (e->fb_text((uint32_t)ax, (uint32_t)ay, one,
                       color) == 0) {
            drawn = 1;
        }
    }
    return drawn;
}

/* 背景消去 (BeginPaint の fErase 用): クラスの背景色で
 * クライアント全体を塗る。背景が透明なら何もしない。 */
static void gui_erase(pe_window *w) {
    uint32_t bg = (w->cls >= 0) ? g_classes[w->cls].bg_color
                                : 0xFFFFFFu;
    if (bg == PE_COLOR_NONE) {
        return;
    }
    gui_fill(w, 0, 0, w->w, w->h, bg);
}

/* ---- コントロールの描画 (段階 4、ホスト実装) ---- */

/* 枠線 (1px) を窓の内側の (x, y) から描く。 */
static void ctrl_frame_at(pe_window *w, int32_t x, int32_t y,
                          uint32_t fw, uint32_t fh, uint32_t color) {
    gui_fill(w, x, y, fw, 1, color);
    gui_fill(w, x, y + (int32_t)fh - 1, fw, 1, color);
    gui_fill(w, x, y, 1, fh, color);
    gui_fill(w, x + (int32_t)fw - 1, y, 1, fh, color);
}

/* コントロールの文字を描く (窓の右端で切る)。描画フックの
 * 文字はグリフ背景が黒固定なので、文字は白で描く (明るい
 * 地のコントロールでは黒い帯の上に白文字になる)。 */
static void ctrl_text(pe_window *w, int32_t x, int32_t y,
                      const char *s) {
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_text == NULL) {
        return;
    }
    if (x < 0 || y < 0 || x >= (int32_t)w->w ||
        y >= (int32_t)w->h) {
        return;
    }
    char buf[128];
    size_t n = strlen(s);
    size_t maxch = (size_t)((int32_t)w->w - x) / 16;
    if (n > maxch) {
        n = maxch;
    }
    if (n >= sizeof(buf)) {
        n = sizeof(buf) - 1;
    }
    memcpy(buf, s, n);
    buf[n] = '\0';
    if (n > 0) {
        gui_text(w, x, y, buf, 0xFFFFFF);
    }
}

/* 無効なコントロールの淡色化 (段階 8): 有効なときは
 * on、無効なときは off を返す。 */
static uint32_t ctrl_dim(const pe_window *w, uint32_t on,
                         uint32_t off) {
    return w->enabled ? on : off;
}

/* ---- スクロールバー (段階 8) ----
 *
 * 範囲と位置とページ量から、矢印の大きさとつまみの
 * 位置・長さを決める。描画と当たり判定とドラッグの
 * 換算はすべてこの寸法でそろえる。ページ量がある
 * ときの実効最大位置は 最大 - ページ + 1。 */
static int sb_max_pos(const pe_window *w) {
    int mp = w->sb_max;
    if (w->sb_page > 0) {
        mp -= w->sb_page - 1;
    }
    if (mp < w->sb_min) {
        mp = w->sb_min;
    }
    return mp;
}

static void sb_clamp(pe_window *w) {
    if (w->sb_pos < w->sb_min) {
        w->sb_pos = w->sb_min;
    }
    int mp = sb_max_pos(w);
    if (w->sb_pos > mp) {
        w->sb_pos = mp;
    }
}

static void sb_geom(const pe_window *w, int32_t *arrow,
                    int32_t *thumb_off, int32_t *thumb_len) {
    int vert = (w->style & SBS_VERT) != 0;
    int32_t len = vert ? (int32_t)w->h : (int32_t)w->w;
    int32_t a = vert ? (int32_t)w->w : (int32_t)w->h;
    if (a > 20) {
        a = 20;
    }
    if (a > len / 2) {
        a = len / 2;
    }
    if (a < 0) {
        a = 0;
    }
    int32_t track = len - 2 * a;
    if (track < 0) {
        track = 0;
    }
    int32_t span = w->sb_max - w->sb_min + 1;
    if (span < 1) {
        span = 1;
    }
    int32_t page = w->sb_page;
    if (page < 0) {
        page = 0;
    }
    if (page > span) {
        page = span;
    }
    int32_t tl = 0;
    if (track > 0) {
        tl = (page > 0) ? (track * page / span) : (track / 8);
        if (tl < 8) {
            tl = 8;
        }
        if (tl > track) {
            tl = track;
        }
    }
    int32_t mp = sb_max_pos(w);
    int32_t pos = w->sb_pos;
    if (pos < w->sb_min) {
        pos = w->sb_min;
    }
    if (pos > mp) {
        pos = mp;
    }
    int32_t off = a;
    if (mp > w->sb_min && track > tl) {
        off = a + (track - tl) * (pos - w->sb_min) /
                      (mp - w->sb_min);
    }
    *arrow = a;
    *thumb_off = off;
    *thumb_len = tl;
}

/* 矢印の三角を (bx, by) から s 四方に描く。
 * dir: 0 = 左、1 = 右、2 = 上、3 = 下。 */
static void sb_arrow(pe_window *w, int32_t bx, int32_t by,
                     int32_t s, int dir, uint32_t color) {
    if (s < 3) {
        return;
    }
    int32_t half = s / 2;
    for (int32_t r = 0; r < s; r++) {
        int32_t t = (r <= half) ? r : (s - 1 - r);
        int32_t wid = (half > 0) ? (s * t / half) : s;
        if (wid <= 0) {
            continue;
        }
        if (wid > s) {
            wid = s;
        }
        if (dir == 0) { /* 左: 頂点は左端中央 */
            gui_fill(w, bx + s - wid, by + r, (uint32_t)wid, 1,
                     color);
        } else if (dir == 1) { /* 右: 頂点は右端中央 */
            gui_fill(w, bx, by + r, (uint32_t)wid, 1, color);
        } else if (dir == 2) { /* 上: 頂点は上端中央 */
            gui_fill(w, bx + r, by + s - wid, 1, (uint32_t)wid,
                     color);
        } else { /* 下: 頂点は下端中央 */
            gui_fill(w, bx + r, by, 1, (uint32_t)wid, color);
        }
    }
}

/* スクロールバー 1 個を描く。 */
static void sb_paint(int i) {
    pe_window *w = &g_windows[i];
    int vert = (w->style & SBS_VERT) != 0;
    int32_t a, off, tl;
    sb_geom(w, &a, &off, &tl);
    uint32_t track_c = ctrl_dim(w, 0xE8E8E8, 0xEFEFEF);
    uint32_t face_c = ctrl_dim(w, 0xF0F0F0, 0xEFEFEF);
    uint32_t thumb_c = ctrl_dim(w, 0xC8C8C8, 0xE0E0E0);
    uint32_t glyph_c = ctrl_dim(w, 0x000000, 0xA0A0A0);
    gui_fill(w, 0, 0, w->w, w->h, track_c);
    int32_t gs = a - 6;
    if (gs < 4) {
        gs = 4;
    }
    if (vert) {
        gui_fill(w, 0, 0, w->w, (uint32_t)a, face_c);
        ctrl_frame_at(w, 0, 0, w->w, (uint32_t)a, 0x808080);
        gui_fill(w, 0, (int32_t)w->h - a, w->w, (uint32_t)a,
                 face_c);
        ctrl_frame_at(w, 0, (int32_t)w->h - a, w->w,
                      (uint32_t)a, 0x808080);
        int32_t gx = ((int32_t)w->w - gs) / 2;
        sb_arrow(w, gx, (a - gs) / 2, gs, 2, glyph_c);
        sb_arrow(w, gx, (int32_t)w->h - a + (a - gs) / 2, gs,
                 3, glyph_c);
        if (tl > 0) {
            gui_fill(w, 0, off, w->w, (uint32_t)tl, thumb_c);
            ctrl_frame_at(w, 0, off, w->w, (uint32_t)tl,
                          0x808080);
        }
    } else {
        gui_fill(w, 0, 0, (uint32_t)a, w->h, face_c);
        ctrl_frame_at(w, 0, 0, (uint32_t)a, w->h, 0x808080);
        gui_fill(w, (int32_t)w->w - a, 0, (uint32_t)a, w->h,
                 face_c);
        ctrl_frame_at(w, (int32_t)w->w - a, 0, (uint32_t)a,
                      w->h, 0x808080);
        int32_t gy = ((int32_t)w->h - gs) / 2;
        sb_arrow(w, (a - gs) / 2, gy, gs, 0, glyph_c);
        sb_arrow(w, (int32_t)w->w - a + (a - gs) / 2, gy, gs,
                 1, glyph_c);
        if (tl > 0) {
            gui_fill(w, off, 0, (uint32_t)tl, w->h, thumb_c);
            ctrl_frame_at(w, off, 0, (uint32_t)tl, w->h,
                          0x808080);
        }
    }
}

/* パスワード文字が設定されていれば、描画用に伏せ字へ
 * 置き換えた写しを作る (段階 11)。本文そのものは
 * 変えないので、GetWindowTextA は実文字列を返す。 */
static void edit_masked(const pe_window *w, const char *src,
                        char *out, size_t cap) {
    size_t n = strlen(src);
    if (n + 1 > cap) {
        n = cap - 1;
    }
    for (size_t i = 0; i < n; i++) {
        out[i] = (w->ed_pw != 0 && src[i] != '\n')
                     ? (char)w->ed_pw
                     : src[i];
    }
    out[n] = '\0';
}

/* オーナードロー対象か (段階 14、段階 16 で拡張)。
 * LISTBOX は FIXED / VARIABLE のどちらでも、COMBOBOX
 * は種別を問わず FIXED / VARIABLE のどちらでも対象。
 * DROPDOWN 系のドロップ一覧は段階 16 で、開いている
 * 間の描画を待ち文脈の連鎖で届ける形にして対象に
 * 加えた (pe.h の段階 16 の項)。 */
static int win_is_owner_draw(const pe_window *w) {
    if (w->ctrl == PE_CTRL_LISTBOX) {
        return (w->style & (LBS_OWNERDRAWFIXED |
                             LBS_OWNERDRAWVARIABLE)) != 0;
    }
    if (w->ctrl == PE_CTRL_COMBOBOX) {
        return (w->style & (CBS_OWNERDRAWFIXED |
                            CBS_OWNERDRAWVARIABLE)) != 0;
    }
    return 0;
}

/* 可変高オーナードローか (段階 16)。 */
static int lb_is_variable(const pe_window *w) {
    if (w->ctrl == PE_CTRL_LISTBOX) {
        return (w->style & LBS_OWNERDRAWVARIABLE) != 0;
    }
    if (w->ctrl == PE_CTRL_COMBOBOX) {
        return (w->style & CBS_OWNERDRAWVARIABLE) != 0;
    }
    return 0;
}

/* LISTBOX / COMBOBOX 一覧の行高 (段階 14):
 * WM_MEASUREITEM で決まった値、未測定なら既定。 */
static int lb_row_h(const pe_window *w) {
    return (w->lb_item_h > 0) ? w->lb_item_h : PE_LB_ROW_H;
}

/* 項目 idx の高さ (段階 16)。可変高では項目ごとの
 * 測定値 (未測定は既定)、固定高オーナードローでは
 * 測定済みの行高、それ以外は既定の行高。描画・
 * 当たり判定・スクロールの全てがこの関数を通る
 * ことで、高さの規則は 1 か所に集まる。 */
static int lb_h_at(const pe_window *w, int idx) {
    if (idx < 0 || idx >= PE_LB_MAX_ITEMS) {
        return PE_LB_ROW_H;
    }
    if (lb_is_variable(w)) {
        return (w->lb_hs[idx] > 0) ? w->lb_hs[idx]
                                   : PE_LB_ROW_H;
    }
    if (win_is_owner_draw(w)) {
        return lb_row_h(w);
    }
    return PE_LB_ROW_H;
}

/* 項目 from から to の手前までの高さの合計。 */
static int lb_h_sum(const pe_window *w, int from, int to) {
    int s = 0;
    if (from < 0) {
        from = 0;
    }
    if (to > w->lb_count) {
        to = w->lb_count;
    }
    for (int i = from; i < to; i++) {
        s += lb_h_at(w, i);
    }
    return s;
}

/* 表示先頭 (lb_top) から項目 idx までの縦オフセット
 * (項目領域の上端からの相対 px)。 */
static int lb_y_off(const pe_window *w, int idx) {
    return lb_h_sum(w, w->lb_top, idx);
}

/* lb_top から avail px に収まる項目数 (残りの項目が
 * あれば最低 1)。 */
static int lb_fit_count(const pe_window *w, int avail) {
    int n = 0;
    int acc = 0;
    for (int i = w->lb_top; i < w->lb_count; i++) {
        int ih = lb_h_at(w, i);
        if (n > 0 && acc + ih > avail) {
            break;
        }
        acc += ih;
        n++;
    }
    return n;
}

/* 項目領域の上端からの px オフセット yoff が指す
 * 項目。範囲外 (末尾より下) は -1。 */
static int lb_idx_at_y(const pe_window *w, int yoff) {
    if (yoff < 0) {
        return -1;
    }
    int acc = 0;
    for (int i = w->lb_top; i < w->lb_count; i++) {
        int ih = lb_h_at(w, i);
        if (yoff < acc + ih) {
            return i;
        }
        acc += ih;
    }
    return -1;
}

/* フォーカス矩形 (段階 12): (x, y) から fw x fh の
 * 矩形の縁に、横方向は 2px 描いて 2px 空ける点線を
 * 描く (縦方向も同じ周期で、角は横の周期に合わせる)。
 * 色はコントロールの明るい地の上で見える黒。実物の
 * XOR 描画ではなく単色の点線であることは pe.h に
 * 明記する。 */
static void ctrl_focus_rect(pe_window *w, int32_t x, int32_t y,
                            int32_t fw, int32_t fh) {
    if (fw < 2 || fh < 2) {
        return;
    }
    for (int32_t dx = 0; dx < fw; dx++) {
        if ((dx & 3) >= 2) {
            continue;
        }
        gui_fill(w, x + dx, y, 1, 1, 0x000000);
        gui_fill(w, x + dx, y + fh - 1, 1, 1, 0x000000);
    }
    for (int32_t dy = 1; dy + 1 < fh; dy++) {
        if ((dy & 3) >= 2) {
            continue;
        }
        gui_fill(w, x, y + dy, 1, 1, 0x000000);
        gui_fill(w, x + fw - 1, y + dy, 1, 1, 0x000000);
    }
}

/* コントロール 1 個を描く。 */
static void ctrl_paint_slot(int i) {
    pe_window *w = &g_windows[i];
    if (!w->used || !w->visible || w->ctrl == PE_CTRL_NONE) {
        return;
    }
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    if (w->ctrl == PE_CTRL_BUTTON) {
        uint32_t type = w->style & 0xFu;
        if (type == BS_CHECKBOX || type == BS_AUTOCHECKBOX) {
            gui_fill(w, 0, 0, w->w, w->h,
                     ctrl_dim(w, 0xF0F0F0, 0xE4E4E4));
            int32_t by = ((int32_t)w->h - 13) / 2;
            if (by < 0) {
                by = 0;
            }
            gui_fill(w, 2, by, 13, 13, 0xFFFFFF);
            ctrl_frame_at(w, 2, by, 13, 13, 0x808080);
            if (w->checked) {
                gui_fill(w, 5, by + 3, 7, 7,
                         ctrl_dim(w, 0x000000, 0x808080));
            }
            ctrl_text(w, 20, 2, w->title);
        } else {
            uint32_t face = ctrl_dim(
                w, (g_press_win == i) ? 0xD4D4D4 : 0xF0F0F0,
                0xE0E0E0);
            gui_fill(w, 0, 0, w->w, w->h, face);
            ctrl_frame_at(w, 0, 0, w->w, w->h, 0x808080);
            size_t n = strlen(w->title);
            int32_t tx = ((int32_t)w->w - (int32_t)n * 16) / 2;
            if (tx < 2) {
                tx = 2;
            }
            ctrl_text(w, tx, 2, w->title);
        }
    } else if (w->ctrl == PE_CTRL_STATIC) {
        gui_fill(w, 0, 0, w->w, w->h,
                 ctrl_dim(w, 0xF0F0F0, 0xE4E4E4));
        ctrl_text(w, 4, 2, w->title);
    } else if (w->ctrl == PE_CTRL_LISTBOX) {
        gui_fill(w, 0, 0, w->w, w->h,
                 ctrl_dim(w, 0xFFFFFF, 0xF0F0F0));
        ctrl_frame_at(w, 0, 0, w->w, w->h, 0x808080);
        /* 段階 16: 項目ごとの高さで累積して描く
         * (固定高・非オーナードローでは従来と一致)。 */
        int fit = lb_fit_count(w, (int32_t)w->h - 2);
        int od = win_is_owner_draw(w);
        if (od && w->lb_count == 0) {
            /* 空の一覧も 1 回描かせる (段階 14:
             * itemID -1 の DRAWENTIRE)。 */
            w->od_empty_dirty = 1;
        }
        int32_t ycur = 1;
        for (int r = 0; r < fit; r++) {
            int idx = w->lb_top + r;
            if (idx >= w->lb_count) {
                break;
            }
            int ih = lb_h_at(w, idx);
            if (od) {
                /* 項目の中身はゲストが描く (段階 14)。
                 * ここは描画文脈でゲストを呼べない
                 * ことがあるため、印だけ立てる。 */
                w->od_draw_mask |= (1u << idx);
                ycur += ih;
                continue;
            }
            if (idx == w->lb_sel) {
                gui_fill(w, 1, ycur, w->w - 2,
                         (uint32_t)(ih - 1), 0x2456A6);
            }
            ctrl_text(w, 4, ycur + 1, w->lb_items[idx]);
            ycur += ih;
        }
        if (!od && g_focus_win == i && w->lb_caret >= 0 &&
            w->lb_caret >= w->lb_top &&
            w->lb_caret < w->lb_top + fit) {
            /* キャレットのフォーカス矩形 (段階 16):
             * 項目の矩形の内側に点線を描く。末尾の
             * コントロール全体の矩形 (段階 12) は
             * LISTBOX ではこちらに置き換える。 */
            int32_t cy = 1 + lb_y_off(w, w->lb_caret);
            int chh = lb_h_at(w, w->lb_caret);
            if ((int32_t)w->w >= 6 && chh >= 5) {
                ctrl_focus_rect(w, 2, cy + 1,
                                (int32_t)w->w - 4, chh - 2);
            }
        }
    } else if (w->ctrl == PE_CTRL_EDIT) {
        gui_fill(w, 0, 0, w->w, w->h,
                 ctrl_dim(w, 0xFFFFFF, 0xF0F0F0));
        ctrl_frame_at(w, 0, 0, w->w, w->h, 0x808080);
        edit_fix_sel(w);
        if (edit_is_multiline(w)) {
            /* 複数行 (段階 7): 行ごとに描き、キャレットは
             * その行と列の位置に出す。選択範囲 (段階 9)
             * は文字の色を変えて描き直す (描画フックの
             * グリフ背景が黒固定のため、反転ではなく
             * 色替えで示す)。 */
            int rows = edit_rows(w);
            int lines = edit_line_count(w);
            for (int r = 0; r < rows; r++) {
                int li = w->ed_top + r;
                if (li >= lines) {
                    break;
                }
                int start = edit_line_start(w, li);
                char line[128];
                size_t m = 0;
                while (w->title[start + m] != '\0' &&
                       w->title[start + m] != '\n' &&
                       m + 1 < sizeof(line)) {
                    line[m] = w->title[start + m];
                    m++;
                }
                line[m] = '\0';
                if (w->ed_pw != 0) {
                    /* 伏せ字表示 (段階 11)。 */
                    for (size_t q = 0; q < m; q++) {
                        line[q] = (char)w->ed_pw;
                    }
                }
                ctrl_text(w, 4, 2 + r * PE_EDIT_ROW_H, line);
                int s0 = (w->sel_lo > start) ? w->sel_lo
                                             : start;
                int s1 = (w->sel_hi < start + (int)m)
                             ? w->sel_hi
                             : start + (int)m;
                if (s1 > s0) {
                    char sub[128];
                    size_t sn = (size_t)(s1 - s0);
                    if (sn >= sizeof(sub)) {
                        sn = sizeof(sub) - 1;
                    }
                    memcpy(sub, &w->title[s0], sn);
                    sub[sn] = '\0';
                    if (w->ed_pw != 0) {
                        for (size_t q = 0; q < sn; q++) {
                            sub[q] = (char)w->ed_pw;
                        }
                    }
                    gui_text(w, 4 + (s0 - start) * 12,
                             2 + r * PE_EDIT_ROW_H, sub,
                             0xFFFF00);
                }
            }
            if (g_focus_win == i) {
                int cline, ccol;
                edit_caret_line_col(w, &cline, &ccol);
                if (cline >= w->ed_top &&
                    cline < w->ed_top + rows) {
                    int32_t cx = 5 + ccol * 16;
                    if (cx + 2 > (int32_t)w->w) {
                        cx = (int32_t)w->w - 3;
                    }
                    if (cx > 4) {
                        int32_t cy = 3 + (cline - w->ed_top) *
                                             PE_EDIT_ROW_H;
                        gui_fill(w, cx, cy, 2, 14, 0x000000);
                    }
                }
            }
        } else {
            char disp[512];
            edit_masked(w, w->title, disp, sizeof(disp));
            ctrl_text(w, 4, 2, disp);
            if (w->sel_hi > w->sel_lo) {
                /* 選択範囲 (段階 9): 色を変えて描き直す。 */
                char sub[128];
                size_t sn = (size_t)(w->sel_hi - w->sel_lo);
                if (sn >= sizeof(sub)) {
                    sn = sizeof(sub) - 1;
                }
                memcpy(sub, &w->title[w->sel_lo], sn);
                sub[sn] = '\0';
                if (w->ed_pw != 0) {
                    for (size_t q = 0; q < sn; q++) {
                        sub[q] = (char)w->ed_pw;
                    }
                }
                gui_text(w, 4 + w->sel_lo * 12, 2, sub,
                         0xFFFF00);
            }
            if (g_focus_win == i) {
                /* キャレット: キャレット位置の黒い帯
                 * (段階 9 で末尾固定から位置連動へ)。 */
                int cp = w->caret;
                int tl = (int)strlen(w->title);
                if (cp > tl) {
                    cp = tl;
                }
                if (cp < 0) {
                    cp = 0;
                }
                int32_t cx = 5 + (int32_t)cp * 16;
                if (cx + 2 > (int32_t)w->w) {
                    cx = (int32_t)w->w - 3;
                }
                if (cx > 4) {
                    uint32_t chh = (w->h > 8) ? w->h - 6 : 1;
                    gui_fill(w, cx, 3, 2, chh, 0x000000);
                }
            }
        }
    } else if (w->ctrl == PE_CTRL_COMBOBOX) {
        /* COMBOBOX (段階 10): 上端 24px が編集部
         * (DROPDOWNLIST は表示専用で右端にボタン)、
         * SIMPLE ではその下に一覧が常時出る。
         * DROPDOWN / DROPDOWNLIST の窓の高さは
         * ドロップ時の最大高さとして保持するだけで、
         * 閉じている間は編集部しか描かない。 */
        uint32_t kind = w->style & 3u;
        int32_t eh = ((int32_t)w->h < PE_CB_EDIT_H)
                         ? (int32_t)w->h
                         : PE_CB_EDIT_H;
        gui_fill(w, 0, 0, w->w, (uint32_t)eh,
                 ctrl_dim(w, 0xFFFFFF, 0xF0F0F0));
        ctrl_frame_at(w, 0, 0, w->w, (uint32_t)eh, 0x808080);
        edit_fix_sel(w);
        if (win_is_owner_draw(w) &&
            kind == CBS_DROPDOWNLIST) {
            /* オーナードローの DROPDOWNLIST (段階 16):
             * 表示部 (選択中項目) はゲストが描く。
             * ここは描画文脈なので印だけ立てる。
             * DROPDOWN の編集部は実物と同じく編集
             * コントロールとしてホストが描く。 */
            w->od_disp_dirty = 1;
        } else {
            ctrl_text(w, 4, 2, w->title);
        }
        if (kind != CBS_DROPDOWNLIST) {
            if (w->sel_hi > w->sel_lo) {
                /* 選択範囲は EDIT と同じく色替えで示す。 */
                char sub[128];
                size_t sn = (size_t)(w->sel_hi - w->sel_lo);
                if (sn >= sizeof(sub)) {
                    sn = sizeof(sub) - 1;
                }
                memcpy(sub, &w->title[w->sel_lo], sn);
                sub[sn] = '\0';
                gui_text(w, 4 + w->sel_lo * 12, 2, sub,
                         0xFFFF00);
            }
            if (g_focus_win == i) {
                int cp = w->caret;
                int tl = (int)strlen(w->title);
                if (cp > tl) {
                    cp = tl;
                }
                if (cp < 0) {
                    cp = 0;
                }
                int32_t cx = 5 + (int32_t)cp * 16;
                if (cx + 2 > (int32_t)w->w) {
                    cx = (int32_t)w->w - 3;
                }
                if (cx > 4) {
                    uint32_t chh = (eh > 8) ? (uint32_t)eh - 6
                                            : 1;
                    gui_fill(w, cx, 3, 2, chh, 0x000000);
                }
            }
        }
        if (kind != CBS_SIMPLE) {
            /* ドロップボタン (右端)。 */
            int32_t bw = PE_CB_BTN_W;
            if (bw > (int32_t)w->w) {
                bw = (int32_t)w->w;
            }
            int32_t bx = (int32_t)w->w - bw;
            gui_fill(w, bx, 1, (uint32_t)bw - 1,
                     (uint32_t)(eh - 2),
                     ctrl_dim(w, 0xF0F0F0, 0xE0E0E0));
            ctrl_frame_at(w, bx, 1, (uint32_t)bw - 1,
                          (uint32_t)(eh - 2), 0x808080);
            int32_t gs = 10;
            sb_arrow(w, bx + (bw - gs) / 2,
                     (eh - gs) / 2, gs, 3,
                     ctrl_dim(w, 0x000000, 0xA0A0A0));
        }
        if (kind == CBS_SIMPLE &&
            (int32_t)w->h > PE_CB_EDIT_H) {
            /* 常時表示の一覧 (LISTBOX と同じ描き方)。
             * オーナードロー (段階 14) では項目の中身は
             * ゲストが描くので印だけ立てる。 */
            int32_t ly = PE_CB_EDIT_H;
            gui_fill(w, 0, ly, w->w, w->h - (uint32_t)ly,
                     ctrl_dim(w, 0xFFFFFF, 0xF0F0F0));
            ctrl_frame_at(w, 0, ly, w->w,
                          w->h - (uint32_t)ly, 0x808080);
            /* 段階 16: 項目ごとの高さで累積 (LISTBOX
             * と同じ)。 */
            int fit = lb_fit_count(w,
                                   (int32_t)w->h - ly - 2);
            int od = win_is_owner_draw(w);
            if (od && w->lb_count == 0) {
                w->od_empty_dirty = 1;
            }
            int32_t ycur = ly + 1;
            for (int r = 0; r < fit; r++) {
                int idx = w->lb_top + r;
                if (idx >= w->lb_count) {
                    break;
                }
                int ih = lb_h_at(w, idx);
                if (od) {
                    w->od_draw_mask |= (1u << idx);
                    ycur += ih;
                    continue;
                }
                if (idx == w->lb_sel) {
                    gui_fill(w, 1, ycur, w->w - 2,
                             (uint32_t)(ih - 1), 0x2456A6);
                }
                ctrl_text(w, 4, ycur + 1, w->lb_items[idx]);
                ycur += ih;
            }
        }
    } else if (w->ctrl == PE_CTRL_SCROLLBAR) {
        sb_paint(i);
    }
    if (g_focus_win == i && !win_is_owner_draw(w) &&
        !(w->ctrl == PE_CTRL_LISTBOX && w->lb_caret >= 0)) {
        /* フォーカス矩形 (段階 12): 外枠の内側 2px の
         * 位置に点線を描く。閉じた DROPDOWN 系コンボ
         * は編集部の帯だけが対象 (当たり判定と同じ)。
         * オーナードロー (段階 14) ではホストは描かず、
         * ゲストが ODS_FOCUS で自分で描く。LISTBOX は
         * 段階 16 からキャレット項目の矩形 (一覧の
         * 描画部で描く) に置き換える。 */
        int32_t fh = (int32_t)w->h;
        if (w->ctrl == PE_CTRL_COMBOBOX &&
            (w->style & 3u) != CBS_SIMPLE &&
            fh > PE_CB_EDIT_H) {
            fh = PE_CB_EDIT_H;
        }
        if ((int32_t)w->w >= 6 && fh >= 6) {
            ctrl_focus_rect(w, 2, 2, (int32_t)w->w - 4,
                            fh - 4);
        }
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* 親の子コントロールを全部描き直す (親の再描画で上書き
 * された分を戻すために、EndPaint などから呼ぶ)。 */
static void ctrl_repaint_children(int parent_slot) {
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].parent == parent_slot &&
            g_windows[i].ctrl != PE_CTRL_NONE) {
            ctrl_paint_slot(i);
        }
    }
}

/* ---- スクロールバーの状態操作 (段階 8) ----
 *
 * API と SBM_* メッセージの両方がここを通る。位置は
 * 必ず [最小, 実効最大] に丸める。コントロールは自分
 * では位置を動かさない (クリックやドラッグは通知を
 * 送るだけ) ので、位置の変更はアプリの応答として
 * ここに来る。 */

/* メッセージキューはこの先で定義する。 */
static int queue_push(uint64_t hwnd, uint32_t msg,
                      uint64_t wp, uint64_t lp, uint32_t ch);

/* 位置を設定し、旧位置を返す。 */
static int sb_apply_pos(int slot, int pos, int redraw) {
    pe_window *w = &g_windows[slot];
    int old = w->sb_pos;
    w->sb_pos = pos;
    sb_clamp(w);
    if (redraw && w->sb_pos != old) {
        ctrl_paint_slot(slot);
    }
    return old;
}

static void sb_apply_range(int slot, int mn, int mx,
                           int redraw) {
    pe_window *w = &g_windows[slot];
    if (mx < mn) {
        mx = mn;
    }
    w->sb_min = mn;
    w->sb_max = mx;
    sb_clamp(w);
    if (redraw) {
        ctrl_paint_slot(slot);
    }
}

/* SCROLLINFO (28 バイト) を読み、fMask の分を適用する。
 * 成功時は現在の位置、失敗は -1 (エラーコード設定済み)。 */
static int sb_set_info(int slot, uint64_t info_ptr,
                       int redraw) {
    if (!compat_ptr_ok(info_ptr, 28)) {
        g_last_error = 998;
        return -1;
    }
    const int32_t *q = (const int32_t *)(uintptr_t)info_ptr;
    if (q[0] < 28) {
        g_last_error = 87;
        return -1;
    }
    uint32_t mask = (uint32_t)q[1];
    pe_window *w = &g_windows[slot];
    if (mask & SIF_RANGE) {
        w->sb_min = q[2];
        w->sb_max = q[3];
        if (w->sb_max < w->sb_min) {
            w->sb_max = w->sb_min;
        }
    }
    if (mask & SIF_PAGE) {
        w->sb_page = (q[4] < 0) ? 0 : q[4];
    }
    if (mask & SIF_POS) {
        w->sb_pos = q[5];
    }
    sb_clamp(w);
    if (redraw) {
        ctrl_paint_slot(slot);
    }
    return w->sb_pos;
}

/* SCROLLINFO へ fMask の分を書き戻す。 */
static int sb_get_info(int slot, uint64_t info_ptr) {
    if (!compat_ptr_ok(info_ptr, 28)) {
        g_last_error = 998;
        return 0;
    }
    int32_t *q = (int32_t *)(uintptr_t)info_ptr;
    if (q[0] < 28) {
        g_last_error = 87;
        return 0;
    }
    uint32_t mask = (uint32_t)q[1];
    const pe_window *w = &g_windows[slot];
    if (mask & SIF_RANGE) {
        q[2] = w->sb_min;
        q[3] = w->sb_max;
    }
    if (mask & SIF_PAGE) {
        q[4] = w->sb_page;
    }
    if (mask & SIF_POS) {
        q[5] = w->sb_pos;
    }
    if (mask & SIF_TRACKPOS) {
        q[6] = (g_sb_drag == slot) ? g_sb_drag_pos : w->sb_pos;
    }
    return 1;
}

/* 通知を親へ送る: WM_HSCROLL / WM_VSCROLL、wParam の
 * 下位 16 ビットがコード、上位 16 ビットが位置、
 * lParam がコントロールのハンドル。 */
static void sb_notify(int slot, uint32_t code, int pos) {
    pe_window *w = &g_windows[slot];
    if (w->parent < 0 || !g_windows[w->parent].used) {
        return;
    }
    uint32_t msg = (w->style & SBS_VERT) ? WM_VSCROLL
                                         : WM_HSCROLL;
    uint64_t wp = (uint64_t)(code & 0xFFFFu) |
                  ((uint64_t)(uint16_t)pos << 16);
    queue_push(win_hwnd(w->parent), msg, wp, win_hwnd(slot),
               0);
}

/* クリック位置の判定: 0 = 最小側の矢印、1 = 最大側の
 * 矢印、2 = つまみ、3 = つまみより最小側の軌道、
 * 4 = 最大側の軌道。c は軸方向のコントロール内座標。 */
static int sb_hit(const pe_window *w, int32_t c) {
    int vert = (w->style & SBS_VERT) != 0;
    int32_t a, off, tl;
    sb_geom(w, &a, &off, &tl);
    int32_t len = vert ? (int32_t)w->h : (int32_t)w->w;
    if (c < 0 || c >= len) {
        return -1;
    }
    if (c < a) {
        return 0;
    }
    if (c >= len - a) {
        return 1;
    }
    if (tl > 0 && c >= off && c < off + tl) {
        return 2;
    }
    if (c < off) {
        return 3;
    }
    return 4;
}

/* ドラッグ中のマウス座標から通知する位置を求める。 */
static int sb_drag_pos_at(const pe_window *w, int32_t c) {
    int vert = (w->style & SBS_VERT) != 0;
    int32_t a, off, tl;
    sb_geom(w, &a, &off, &tl);
    (void)off;
    int32_t len = vert ? (int32_t)w->h : (int32_t)w->w;
    int32_t track = len - 2 * a;
    int mp = sb_max_pos(w);
    int32_t noff = g_sb_drag_off0 + (c - g_sb_drag_c0);
    if (noff < a) {
        noff = a;
    }
    if (track > tl && noff > a + track - tl) {
        noff = a + track - tl;
    }
    if (track <= tl || mp <= w->sb_min) {
        return w->sb_min;
    }
    int pos = w->sb_min +
              (int)((noff - a) * (int64_t)(mp - w->sb_min) /
                    (track - tl));
    if (pos < w->sb_min) {
        pos = w->sb_min;
    }
    if (pos > mp) {
        pos = mp;
    }
    return pos;
}

/* ---- メッセージキュー ---- */

static int queue_push(uint64_t hwnd, uint32_t msg, uint64_t wp,
                      uint64_t lp, uint32_t ch) {
    if (g_q_len >= PE_MSGQ_LEN) {
        return -1;
    }
    int at = (g_q_head + g_q_len) % PE_MSGQ_LEN;
    g_queue[at].hwnd = hwnd;
    g_queue[at].msg = msg;
    g_queue[at].wp = wp;
    g_queue[at].lp = lp;
    g_queue[at].ch = ch;
    g_q_len++;
    return 0;
}

static void queue_pop(void) {
    if (g_q_len > 0) {
        g_q_head = (g_q_head + 1) % PE_MSGQ_LEN;
        g_q_len--;
    }
}

/* MSG (48 バイト) をゲストへ書く。 */
/* MSG (48 バイト) をホスト側バッファへ描く。 */
static void msg_render(uint8_t *p, const pe_msg *m) {
    memset(p, 0, 48);
    *(uint64_t *)(p + 0) = m->hwnd;
    *(uint32_t *)(p + 8) = m->msg;
    *(uint64_t *)(p + 16) = m->wp;
    *(uint64_t *)(p + 24) = m->lp;
    *(uint32_t *)(p + 32) =
        (g_pe_io.tick_ms != NULL) ? g_pe_io.tick_ms() : 0;
    *(int32_t *)(p + 36) = g_mouse_x;
    *(int32_t *)(p + 40) = g_mouse_y;
}

/* ゲストの MSG 領域へ書く。ディスパッチ文脈 (ゲストの
 * ページテーブルが有効な間) でのみ呼ぶこと。ランナー
 * 文脈では pe_gui_wait_take + guest_copy_in を使う。 */
static int msg_write(uint64_t out_ptr, const pe_msg *m) {
    if (!compat_ptr_ok(out_ptr, 48)) {
        return -1;
    }
    msg_render((uint8_t *)(uintptr_t)out_ptr, m);
    return 0;
}

/* 取り出せるメッセージがあれば *out に入れる。remove が
 * 真なら消費する (WM_PAINT は BeginPaint まで残る)。
 * 戻り値: 1 = あった (result は GetMessage の戻り値)、
 * 0 = 無い、-1 = 書き込み失敗。 */
static int gui_try_message(pe_msg *out, int remove,
                           uint64_t *result) {
    if (g_q_len > 0) {
        *out = g_queue[g_q_head];
        if (remove) {
            queue_pop();
        }
        *result = 1;
        return 1;
    }
    if (g_quit_set) {
        memset(out, 0, sizeof(*out));
        out->hwnd = 0;
        out->msg = WM_QUIT;
        out->wp = g_quit_code;
        if (remove) {
            g_quit_set = 0;
        }
        *result = 0;
        return 1;
    }
    /* WM_TIMER (段階 7): 期限の来たタイマーを合成する。
     * 投稿済みメッセージと終了通知より後、WM_PAINT
     * より先 (実物の優先順位に合わせる)。lParam には
     * TIMERPROC のアドレスを入れ、DispatchMessage が
     * 実物と同じくコールバックを直接呼ぶ。取り出す
     * ときに次回分へ進め、遅れは間引く (実物も
     * WM_TIMER は合体する)。時刻源が無い文脈では
     * タイマーは発火しない。 */
    {
        uint32_t now = pe_now();
        if (g_pe_io.tick_ms != NULL) {
            for (int i = 0; i < PE_MAX_TIMERS; i++) {
                pe_timer *t = &g_timers[i];
                if (!t->used ||
                    (int32_t)(now - t->next) < 0) {
                    continue;
                }
                memset(out, 0, sizeof(*out));
                out->hwnd = (t->win >= 0) ? win_hwnd(t->win)
                                          : 0;
                out->msg = WM_TIMER;
                out->wp = t->id;
                out->lp = t->proc;
                if (remove) {
                    t->next = now + t->elapse;
                }
                *result = 1;
                return 1;
            }
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used && g_windows[i].dirty) {
            if (g_windows[i].ctrl != PE_CTRL_NONE) {
                /* コントロールの再描画はホストがその場で
                 * 行う (WM_PAINT は届けない)。 */
                g_windows[i].dirty = 0;
                ctrl_paint_slot(i);
                continue;
            }
            if (g_windows[i].is_dlg) {
                /* ダイアログの背景もホストが塗る
                 * (段階 9: WM_PAINT は DlgProc へ
                 * 届けない)。 */
                g_windows[i].dirty = 0;
                dlg_paint(i);
                continue;
            }
            memset(out, 0, sizeof(*out));
            out->hwnd = win_hwnd(i);
            out->msg = WM_PAINT;
            *result = 1;
            return 1;
        }
    }
    return 0;
}

/* ---- LISTBOX の補助 (段階 5) ---- */

/* 選択項目が見えるように表示先頭を調整する。
 * 段階 16 で項目ごとの高さ (累積 px) で判定する形に
 * 一般化した (固定高では従来の行数判定と一致する)。 */
static void lb_ensure_visible(pe_window *w) {
    if (w->lb_sel < 0) {
        return;
    }
    if (w->lb_sel < w->lb_top) {
        w->lb_top = w->lb_sel;
    }
    int avail = (int32_t)w->h - 2;
    while (w->lb_top < w->lb_sel &&
           lb_y_off(w, w->lb_sel) +
                       lb_h_at(w, w->lb_sel) >
                   avail) {
        w->lb_top++;
    }
    if (w->lb_top < 0) {
        w->lb_top = 0;
    }
}

/* キャレットが見えるように表示先頭を調整する
 * (段階 16、LB_SETCARETINDEX の lParam 付きと、
 * キー操作でキャレットが動いたとき)。 */
static void lb_caret_ensure_visible(pe_window *w) {
    if (w->lb_caret < 0) {
        return;
    }
    if (w->lb_caret < w->lb_top) {
        w->lb_top = w->lb_caret;
    }
    int avail = (int32_t)w->h - 2;
    while (w->lb_top < w->lb_caret &&
           lb_y_off(w, w->lb_caret) +
                       lb_h_at(w, w->lb_caret) >
                   avail) {
        w->lb_top++;
    }
    if (w->lb_top < 0) {
        w->lb_top = 0;
    }
}

/* 項目ストアへ 1 件挿入した後の付け替え (段階 16):
 * 項目ごとの高さと測定待ちビットをずらし、新しい
 * 項目に測定の印を付け、キャレットを追随させる。
 * 呼び出し側が lb_count を増やした後に呼ぶ。 */
static void lb_after_insert(pe_window *w, int at) {
    for (int k = w->lb_count - 1; k > at; k--) {
        w->lb_hs[k] = w->lb_hs[k - 1];
    }
    w->lb_hs[at] = 0;
    uint32_t m = w->od_measure_mask;
    uint32_t below = (at == 0)
                         ? 0
                         : (m & ((1u << at) - 1u));
    uint32_t above = (m & (~0u << at)) << 1;
    w->od_measure_mask = below | above;
    if (lb_is_variable(w)) {
        w->od_measure_mask |= (1u << at);
    }
    if (w->lb_caret >= at) {
        w->lb_caret++;
    }
    if (w->lb_caret < 0 && w->lb_count > 0) {
        w->lb_caret = 0;
    }
}

/* 項目ストアから 1 件削除した後の付け替え (段階 16)。
 * 呼び出し側が lb_count を減らした後に呼ぶ。 */
static void lb_after_delete(pe_window *w, int at) {
    for (int k = at; k < w->lb_count; k++) {
        w->lb_hs[k] = w->lb_hs[k + 1];
    }
    if (w->lb_count < PE_LB_MAX_ITEMS) {
        w->lb_hs[w->lb_count] = 0;
    }
    uint32_t m = w->od_measure_mask;
    uint32_t below = (at == 0)
                         ? 0
                         : (m & ((1u << at) - 1u));
    uint32_t above = (m >> (at + 1)) << at;
    w->od_measure_mask = below | above;
    if (w->lb_caret == at) {
        w->lb_caret = (w->lb_count > 0)
                          ? ((at < w->lb_count)
                                 ? at
                                 : w->lb_count - 1)
                          : -1;
    } else if (w->lb_caret > at) {
        w->lb_caret--;
    }
}

/* 項目ストアを空にした後の付け替え (段階 16)。 */
static void lb_after_reset(pe_window *w) {
    memset(w->lb_hs, 0, sizeof(w->lb_hs));
    w->od_measure_mask = 0;
    w->lb_caret = -1;
}

/* 選択を変える。notify が真なら親へ WM_COMMAND
 * (LBN_SELCHANGE) を送る。オーナードロー (段階 14)
 * ではホストは項目を描かないので、旧・新の項目へ
 * ODA_SELECT の印を立てるだけにする (地と枠は
 * 変わらない)。 */
static void lb_select(int wi, int idx, int notify) {
    pe_window *w = &g_windows[wi];
    if (idx < -1 || idx >= w->lb_count) {
        return;
    }
    if (w->lb_sel == idx) {
        return;
    }
    int old = w->lb_sel;
    w->lb_sel = idx;
    lb_ensure_visible(w);
    if (win_is_owner_draw(w)) {
        if (old >= 0) {
            w->od_sel_mask |= (1u << old);
        }
        if (idx >= 0) {
            w->od_sel_mask |= (1u << idx);
        }
    } else {
        ctrl_paint_slot(wi);
    }
    if (notify && idx >= 0 && w->parent >= 0 &&
        g_windows[w->parent].used) {
        uint64_t wp = ((uint64_t)LBN_SELCHANGE << 16) |
                      (w->ctrl_id & 0xFFFFu);
        queue_push(win_hwnd(w->parent), WM_COMMAND, wp,
                   win_hwnd(wi), 0);
    }
}

/* 待ち中の GetMessage に届けるメッセージがあれば、
 * 書き込み先のゲストアドレスと MSG の 48 バイト、
 * 戻り値を返す。ランナー文脈 (カーネルのページテーブル)
 * から呼ばれるので、ゲストメモリには直接触らず、
 * 実際の書き込みはランナーの guest_copy_in に任せる。 */
int pe_gui_wait_take(uint64_t *out_ptr, uint8_t *buf,
                     uint64_t *result) {
    if (g_wait_len <= 0) {
        return 0;
    }
    pe_wait *wt = &g_waits[g_wait_len - 1];
    if (!compat_ptr_ok(wt->out_ptr, 48)) {
        return 0;
    }
    /* オーナードローの待ち配送 (段階 16): ドロップ
     * 一覧の項目・DROPDOWNLIST の表示部・可変高項目
     * の測定は、ゲストがメッセージ待ちで止まって
     * いる間にも届ける必要がある (ドロップ中の操作
     * はここで進むため)。 */
    if (!g_od_active && !g_cm_active &&
        od_wait_work_pending() &&
        (od_measure_start_next(0, OD_CTX_WAIT) ||
         od_start_next(0, OD_CTX_WAIT))) {
        g_yield = PE_GUI_Y_CALL_AGAIN;
        return 0;
    }
    /* メニューのオーナードロー描画待ち (段階 15):
     * バーからポップアップが開いている間や、バーの
     * 再描画で印が立ったまま待ちに入った場合は、
     * メッセージより先に WM_DRAWITEM の連鎖を届ける
     * (完了後はまた待ちへ戻る)。待ちの文脈では枠は
     * 積まれていないので CALL_AGAIN で届ける。 */
    if (!g_od_active &&
        menu_od_start_next(0, OD_CTX_WAIT)) {
        g_yield = PE_GUI_Y_CALL_AGAIN;
        return 0;
    }
    pe_msg m;
    uint64_t res = 0;
    if (gui_try_message(&m, 0, &res) != 1) {
        return 0;
    }
    msg_render(buf, &m);
    if (m.msg == WM_KEYDOWN) {
        g_last_key_vk = m.wp;
        g_last_key_ch = m.ch;
    }
    /* 取り出した時点で消費する (paint は dirty が本体)。 */
    gui_try_message(&m, 1, &res);
    wt->result = res;
    wt->filled = 1;
    g_final_result = res;
    *out_ptr = wt->out_ptr;
    *result = res;
    return 1;
}

/* ---- 入力 (ランナーから) ---- */

/* ---- 入力 (ランナーから) ---- */

/* サーフェス座標から窓を引く。重なり順 (段階 6) で
 * 一番手前の窓を返す。 */
static int win_from_point(int32_t x, int32_t y) {
    int best = -1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (!w->used || !w->visible) {
            continue;
        }
        /* 無効な窓 (とその子孫) はクリックを受けない
         * (段階 8): 下の有効な窓が拾う。 */
        if (!win_chain_enabled(i)) {
            continue;
        }
        /* WS_EX_TRANSPARENT の窓は当たり判定を
         * 素通りする (段階 15): 下の窓が拾う。 */
        if ((w->ex_style & WS_EX_TRANSPARENT) != 0) {
            continue;
        }
        /* 閉じた DROPDOWN 系コンボ (段階 10) は編集部
         * の帯だけが当たり判定を持つ (窓の高さは
         * ドロップ時の最大高さを含むため)。 */
        int32_t hh = (int32_t)w->h;
        if (w->ctrl == PE_CTRL_COMBOBOX &&
            (w->style & 3u) != CBS_SIMPLE &&
            hh > PE_CB_EDIT_H) {
            hh = PE_CB_EDIT_H;
        }
        if (x >= w->x && x < w->x + (int32_t)w->w &&
            y >= w->y && y < w->y + hh) {
            if (best < 0 || win_occludes(i, best)) {
                best = i;
            }
        }
    }
    return best;
}

/* フォーカスを移す。EDIT とコンボ編集部のキャレット
 * 表示と、段階 12 のフォーカス矩形を追随させるため、
 * 旧・新どちらのフォーカス先もホスト実装コントロール
 * なら描き直す。 */
/* 窓の最上位の先祖が WS_EX_NOACTIVATE を持つか
 * (段階 16)。入力文脈でのみ意味を持つ。 */
static int win_top_noactivate(int slot) {
    int t = win_top_of(slot);
    if (t < 0) {
        return 0;
    }
    return (g_windows[t].ex_style & WS_EX_NOACTIVATE) != 0;
}

static void gui_set_focus(int slot) {
    /* WS_EX_NOACTIVATE (段階 16): マウス入力の文脈
     * では、その系統へのフォーカス移動をしない
     * (SetFocus API からの明示的な移動は従来どおり)。 */
    if (g_noact_input && slot >= 0 &&
        win_top_noactivate(slot)) {
        return;
    }
    int old = g_focus_win;
    g_focus_win = slot;
    if (old >= 0 && old != slot && g_windows[old].used &&
        g_windows[old].ctrl != PE_CTRL_NONE) {
        pe_window *ow = &g_windows[old];
        if (win_is_owner_draw(ow)) {
            /* オーナードロー (段階 14): ホストは項目を
             * 描かないので再描画はせず、フォーカスを
             * 失った項目へ ODA_FOCUS を届けるだけにする
             * (この層ではフォーカス項目 = 選択項目)。 */
            if (ow->lb_sel >= 0) {
                ow->od_foc_mask |= (1u << ow->lb_sel);
            }
        } else {
            ctrl_paint_slot(old);
        }
    }
    if (slot >= 0 && g_windows[slot].used &&
        g_windows[slot].ctrl != PE_CTRL_NONE) {
        pe_window *nw = &g_windows[slot];
        if (win_is_owner_draw(nw)) {
            if (nw->lb_sel >= 0) {
                nw->od_foc_mask |= (1u << nw->lb_sel);
            }
        } else {
            ctrl_paint_slot(slot);
        }
    }
}

/* ボタンのクリック動作: 自動チェックボックスは状態を
 * 反転し、親へ WM_COMMAND (BN_CLICKED) を送る。 */
static void button_click(int slot) {
    pe_window *w = &g_windows[slot];
    if ((w->style & 0xFu) == BS_AUTOCHECKBOX) {
        w->checked = !w->checked;
        ctrl_paint_slot(slot);
    }
    if (w->parent >= 0 && g_windows[w->parent].used) {
        uint64_t wp = ((uint64_t)BN_CLICKED << 16) |
                      (w->ctrl_id & 0xFFFFu);
        queue_push(win_hwnd(w->parent), WM_COMMAND, wp,
                   win_hwnd(slot), 0);
    }
}

/* ---- EDIT の文字列とキャレット (段階 7) ----
 *
 * 窓の文字列は title に持つ。複数行 EDIT (ES_MULTILINE)
 * では行の区切りを '\n' で保持し、ゲストとの受け渡し
 * (WM_GETTEXT / GetWindowTextA) では実物と同じく
 * "\r\n" へ広げ、受け取り (WM_SETTEXT /
 * SetWindowTextA) では "\r\n" を '\n' に畳む。
 * 単一行 EDIT と他の窓では従来どおり素通しする。 */

static int edit_is_multiline(const pe_window *w) {
    return w->ctrl == PE_CTRL_EDIT &&
           (w->style & ES_MULTILINE) != 0;
}

/* ゲストから来た文字列を窓へ入れる。複数行 EDIT では
 * 改行を畳んでキャレットを末尾へ置く。EDIT では
 * EM_SETLIMITTEXT の上限 (ゲストから見た文字数) で
 * 切り取る (段階 9)。選択範囲は末尾の空選択へ戻る。 */
static void win_set_text(pe_window *w, const char *text) {
    /* 編集部の無いコンボ (CBS_DROPDOWNLIST、段階 10):
     * 項目がある間は、文字列と一致する項目を選ぶ。
     * 一致しなければ表示は変えない (実物と同じ)。
     * 項目がまだ無いときは通常どおり文字列を持つ。 */
    if (w->ctrl == PE_CTRL_COMBOBOX &&
        (w->style & 3u) == CBS_DROPDOWNLIST &&
        w->lb_count > 0) {
        for (int i = 0; i < w->lb_count; i++) {
            if (strcmp(w->lb_items[i], text) == 0) {
                w->lb_sel = i;
                size_t n = strlen(text);
                if (n >= sizeof(w->title)) {
                    n = sizeof(w->title) - 1;
                }
                memcpy(w->title, text, n);
                w->title[n] = '\0';
                w->caret = (int)n;
                w->sel_lo = w->sel_hi = (int)n;
                return;
            }
        }
        return;
    }
    int is_edit = (w->ctrl == PE_CTRL_EDIT) ||
                  (w->ctrl == PE_CTRL_COMBOBOX &&
                   (w->style & 3u) != CBS_DROPDOWNLIST);
    /* EDIT 以外の窓の文字列は従来どおり 127 文字まで。 */
    int limit = is_edit ? w->ed_limit : 127;
    if (limit < 0) {
        limit = 0;
    }
    if (!edit_is_multiline(w)) {
        size_t n = 0;
        while (text[n] != '\0' && n < (size_t)limit &&
               n + 1 < sizeof(w->title)) {
            w->title[n] = text[n];
            n++;
        }
        w->title[n] = '\0';
        if (is_edit) {
            w->caret = (int)n;
            w->sel_lo = w->sel_hi = (int)n;
        }
        return;
    }
    size_t n = 0;
    int ext = 0;
    for (size_t i = 0; text[i] != '\0' &&
                    n + 1 < sizeof(w->title); i++) {
        char c = text[i];
        int adv = 1;
        if (c == '\r') {
            if (text[i + 1] == '\n') {
                i++;
            }
            c = '\n';
            adv = 2;
        }
        if (ext + adv > limit) {
            break;
        }
        w->title[n++] = c;
        ext += adv;
    }
    w->title[n] = '\0';
    w->caret = (int)n;
    w->sel_lo = w->sel_hi = (int)n;
    w->ed_top = 0;
}

/* ゲストから見える文字列の長さ (終端を含まない)。 */
static size_t win_text_len(const pe_window *w) {
    size_t n = strlen(w->title);
    if (edit_is_multiline(w)) {
        for (size_t i = 0; w->title[i] != '\0'; i++) {
            if (w->title[i] == '\n') {
                n++;
            }
        }
    }
    return n;
}

/* ゲストから見える文字列を out へ最大 max-1 文字写し、
 * 終端を付け、写した文字数を返す。 */
static size_t win_copy_text_out(const pe_window *w, char *out,
                                size_t max) {
    if (max == 0) {
        return 0;
    }
    size_t n = 0;
    int ml = edit_is_multiline(w);
    for (size_t i = 0; w->title[i] != '\0'; i++) {
        if (ml && w->title[i] == '\n') {
            if (n + 2 > max - 1) {
                break;
            }
            out[n++] = '\r';
            out[n++] = '\n';
        } else {
            if (n + 1 > max - 1) {
                break;
            }
            out[n++] = w->title[i];
        }
    }
    out[n] = '\0';
    return n;
}

/* EDIT の行の数。 */
static int edit_line_count(const pe_window *w) {
    int lines = 1;
    for (size_t i = 0; w->title[i] != '\0'; i++) {
        if (w->title[i] == '\n') {
            lines++;
        }
    }
    return lines;
}

/* line 行目の先頭オフセット (範囲外は -1)。 */
static int edit_line_start(const pe_window *w, int line) {
    int cur = 0;
    size_t i = 0;
    while (cur < line) {
        if (w->title[i] == '\0') {
            return -1;
        }
        if (w->title[i] == '\n') {
            cur++;
        }
        i++;
    }
    return (int)i;
}

/* キャレットの行と列 (文字数)。 */
static void edit_caret_line_col(const pe_window *w, int *line,
                                int *col) {
    int ln = 0;
    int start = 0;
    int caret = w->caret;
    if (caret < 0) {
        caret = 0;
    }
    if (caret > (int)strlen(w->title)) {
        caret = (int)strlen(w->title);
    }
    for (int i = 0; i < caret; i++) {
        if (w->title[i] == '\n') {
            ln++;
            start = i + 1;
        }
    }
    *line = ln;
    *col = caret - start;
}

/* EDIT の座標変換 (段階 9): 内部位置 (title のバイト
 * 位置、改行は '\n' の 1 文字) と、ゲストから見た
 * 位置 (複数行では改行を "\r\n" の 2 文字と数える)
 * の相互変換。単一行では同一。EM_* 系はゲスト側の
 * 座標で受け渡す。 */
static int edit_to_ext(const pe_window *w, int internal) {
    if (!edit_is_multiline(w)) {
        return internal;
    }
    int len = (int)strlen(w->title);
    if (internal > len) {
        internal = len;
    }
    if (internal < 0) {
        internal = 0;
    }
    int ext = internal;
    for (int i = 0; i < internal; i++) {
        if (w->title[i] == '\n') {
            ext++;
        }
    }
    return ext;
}

static int edit_to_int(const pe_window *w, int external) {
    if (!edit_is_multiline(w)) {
        int len = (int)strlen(w->title);
        if (external > len) {
            external = len;
        }
        return (external < 0) ? 0 : external;
    }
    if (external < 0) {
        external = 0;
    }
    int ext = 0;
    int i = 0;
    while (w->title[i] != '\0' && ext < external) {
        ext += (w->title[i] == '\n') ? 2 : 1;
        if (ext > external) {
            /* 改行の途中は内部位置を進めない (行頭に
             * 寄せる)。 */
            break;
        }
        i++;
    }
    return i;
}

/* 選択範囲を整える (範囲内へ丸め、lo <= hi)。 */
static void edit_fix_sel(pe_window *w) {
    int len = (int)strlen(w->title);
    if (w->sel_lo < 0) {
        w->sel_lo = 0;
    }
    if (w->sel_hi > len) {
        w->sel_hi = len;
    }
    if (w->sel_lo > w->sel_hi) {
        int t = w->sel_lo;
        w->sel_lo = w->sel_hi;
        w->sel_hi = t;
    }
    if (w->caret < 0) {
        w->caret = 0;
    }
    if (w->caret > len) {
        w->caret = len;
    }
}

/* [lo, hi) を ins (内部形式、複数行では '\n' 区切り)
 * で置き換える。上限 (ed_limit、ゲスト側文字数) と
 * バッファに収まらなければ切り詰める。新しい
 * キャレット位置 (内部) を返し、選択はそこへ畳む。
 * 中身が変わらなければ -1。 */
static int edit_replace_range(pe_window *w, int lo, int hi,
                              const char *ins) {
    int len = (int)strlen(w->title);
    if (lo < 0) {
        lo = 0;
    }
    if (hi > len) {
        hi = len;
    }
    if (lo > hi) {
        lo = hi;
    }
    /* ゲスト側文字数での空き。 */
    int ext_len = (int)win_text_len(w);
    int ext_del = edit_to_ext(w, hi) - edit_to_ext(w, lo);
    int room = w->ed_limit - (ext_len - ext_del);
    size_t ilen = strlen(ins);
    size_t take = 0;
    int ext_add = 0;
    while (take < ilen) {
        int adv = (edit_is_multiline(w) && ins[take] == '\n')
                      ? 2
                      : 1;
        if (ext_add + adv > room) {
            break;
        }
        ext_add += adv;
        take++;
    }
    if ((int)take >= (int)sizeof(w->title) - (len - (hi - lo))) {
        take = (size_t)((int)sizeof(w->title) - 1 -
                        (len - (hi - lo)));
    }
    if (take == 0 && hi == lo) {
        return -1;
    }
    memmove(&w->title[lo + (int)take], &w->title[hi],
            (size_t)(len - hi) + 1);
    memcpy(&w->title[lo], ins, take);
    w->caret = lo + (int)take;
    w->sel_lo = w->sel_hi = w->caret;
    return w->caret;
}

/* 変更前のスナップショットを取り、成功したら取り消し
 * 用に確定する変更操作 (段階 11)。edit_replace_range が
 * 「変わらない」と返したらスナップショットは捨てる
 * (失敗した挿入は取り消し対象にならない)。成功時は
 * 変更フラグ (EM_GETMODIFY) も立てる。 */
static int edit_mutate(pe_window *w, int lo, int hi,
                       const char *ins) {
    char snap[512];
    strcpy(snap, w->title);
    int sc = w->caret, sl = w->sel_lo, sh = w->sel_hi;
    int r = edit_replace_range(w, lo, hi, ins);
    if (r >= 0) {
        strcpy(w->ed_undo, snap);
        w->ed_undo_caret = sc;
        w->ed_undo_lo = sl;
        w->ed_undo_hi = sh;
        w->ed_canundo = 1;
        w->ed_modify = 1;
    }
    return r;
}

/* プログラムからの文字列設定 (WM_SETTEXT /
 * SetWindowTextA / SetDlgItemTextA / SetDlgItemInt)
 * の前処理 (段階 11): EDIT では取り消しスナップ
 * ショットを取り、変更フラグは立てない (0 に戻す)。
 * 作成時の初期文字列には使わない。 */
static void edit_prog_set_snapshot(pe_window *w) {
    if (w->ctrl != PE_CTRL_EDIT) {
        return;
    }
    strcpy(w->ed_undo, w->title);
    w->ed_undo_caret = w->caret;
    w->ed_undo_lo = w->sel_lo;
    w->ed_undo_hi = w->sel_hi;
    w->ed_canundo = 1;
    w->ed_modify = 0;
}

/* EDIT の表示できる行数。 */
static int edit_rows(const pe_window *w) {
    int rows = ((int32_t)w->h - 4) / PE_EDIT_ROW_H;
    return (rows < 1) ? 1 : rows;
}

/* キャレットが見えるように表示先頭行を調整する。 */
static void edit_ensure_caret_visible(pe_window *w) {
    int line, col;
    edit_caret_line_col(w, &line, &col);
    int rows = edit_rows(w);
    if (line < w->ed_top) {
        w->ed_top = line;
    }
    if (line >= w->ed_top + rows) {
        w->ed_top = line - rows + 1;
    }
    if (w->ed_top < 0) {
        w->ed_top = 0;
    }
}

/* フォーカス中の EDIT へキーを入れる。段階 9 で
 * 選択範囲 (EM_SETSEL で作る) を含むキャレット
 * モデルに統一した: 入力と Backspace は選択範囲を
 * 置き換え、左右キーでキャレットが動き (選択が
 * あればその端へ畳む)、複数行では上下キーで行を
 * 跨ぐ。段階 11 で Home / End と Shift 付き移動の
 * 選択拡張を足した: Shift を伴う移動はアンカー
 * (選択のキャレットと反対側の端、選択が無ければ
 * キャレット自身) を固定してキャレットだけを動か
 * し、選択はその間になる。変更は edit_mutate 経由
 * で取り消しスナップショットと変更フラグを持つ。
 * 読み取り専用 (EM_SETREADONLY / ES_READONLY) では
 * 文字の変更だけを拒む。変わったら親へ WM_COMMAND
 * (EN_CHANGE) を送る (キャレット移動だけでは
 * 送らない)。 */
static void edit_key(int slot, const pe_input_event *ev) {
    pe_window *w = &g_windows[slot];
    int ml = edit_is_multiline(w);
    edit_fix_sel(w);
    int caret = w->caret;
    int slo = w->sel_lo, shi = w->sel_hi;
    int changed = 0;
    int moved = 0;
    int sel_kept = 0; /* Shift 拡張: 選択を畳まない */
    if (ev->vk == 0x26 || ev->vk == 0x28 ||
        ev->vk == 0x25 || ev->vk == 0x27 ||
        ev->vk == 0x24 || ev->vk == 0x23) {
        /* 移動キー (上下左右と Home / End)。 */
        int len = (int)strlen(w->title);
        int anchor = (shi > slo)
                         ? ((caret == shi) ? slo : shi)
                         : caret;
        int nc = caret;
        if (ev->vk == 0x26 || ev->vk == 0x28) {
            if (ml) {
                int line, col;
                edit_caret_line_col(w, &line, &col);
                int target = (ev->vk == 0x26) ? line - 1
                                              : line + 1;
                if (target >= 0 &&
                    target < edit_line_count(w)) {
                    int start = edit_line_start(w, target);
                    int llen = 0;
                    while (w->title[start + llen] != '\0' &&
                           w->title[start + llen] != '\n') {
                        llen++;
                    }
                    nc = start + ((col < llen) ? col : llen);
                }
            }
        } else if (ev->vk == 0x25) { /* Left */
            if (!ev->shift && shi > slo) {
                nc = slo;
            } else if (caret > 0) {
                nc = caret - 1;
            }
        } else if (ev->vk == 0x27) { /* Right */
            if (!ev->shift && shi > slo) {
                nc = shi;
            } else if (caret < len) {
                nc = caret + 1;
            }
        } else if (ev->vk == 0x24) { /* Home */
            if (ml) {
                int line, col;
                edit_caret_line_col(w, &line, &col);
                nc = edit_line_start(w, line);
            } else {
                nc = 0;
            }
        } else { /* End */
            if (ml) {
                int line, col;
                edit_caret_line_col(w, &line, &col);
                int st = edit_line_start(w, line);
                int llen = 0;
                while (w->title[st + llen] != '\0' &&
                       w->title[st + llen] != '\n') {
                    llen++;
                }
                nc = st + llen;
            } else {
                nc = len;
            }
        }
        if (ev->shift) {
            if (nc != caret) {
                w->caret = nc;
                w->sel_lo = (anchor < nc) ? anchor : nc;
                w->sel_hi = (anchor < nc) ? nc : anchor;
                moved = 1;
                sel_kept = 1;
            }
        } else if (nc != caret || shi > slo) {
            caret = nc;
            moved = 1;
        }
    } else if (ev->ch == 0x08) { /* Backspace */
        if (!w->ed_readonly) {
            if (shi > slo) {
                changed = edit_mutate(w, slo, shi, "") >= 0;
            } else if (caret > 0) {
                changed = edit_mutate(w, caret - 1, caret,
                                      "") >= 0;
            }
            if (changed) {
                caret = w->caret;
            }
        }
    } else if (ev->ch == '\r' || ev->ch == '\n') {
        if (ml && !w->ed_readonly) {
            changed = edit_mutate(w, slo, shi, "\n") >= 0;
            if (changed) {
                caret = w->caret;
            }
        }
        /* 単一行の Enter は従来どおり何もしない。 */
    } else if (ev->ch >= 0x20 && ev->ch != 0x7F) {
        if (!w->ed_readonly) {
            char one[2] = {(char)ev->ch, '\0'};
            changed = edit_mutate(w, slo, shi, one) >= 0;
            if (changed) {
                caret = w->caret;
            }
        }
    }
    if (!changed && !moved) {
        return;
    }
    if (!changed && !sel_kept) {
        /* キャレット移動だけ: 選択はキャレットへ畳む。 */
        w->caret = caret;
        w->sel_lo = w->sel_hi = caret;
    }
    if (ml) {
        edit_ensure_caret_visible(w);
    }
    ctrl_paint_slot(slot);
    if (changed && w->parent >= 0 &&
        g_windows[w->parent].used) {
        uint64_t wp = ((uint64_t)EN_CHANGE << 16) |
                      (w->ctrl_id & 0xFFFFu);
        queue_push(win_hwnd(w->parent), WM_COMMAND, wp,
                   win_hwnd(slot), 0);
    }
}

/* ---- MessageBox の描画と入力 ---- */

static void msgbox_btn_rects(int32_t *ok_x, int32_t *cancel_x,
                             int32_t *btn_y) {
    *btn_y = g_msgbox.y + PE_MB_H - PE_MB_BTN_H - 12;
    if (g_msgbox.has_cancel) {
        *ok_x = g_msgbox.x + PE_MB_W / 2 - PE_MB_BTN_W - 8;
        *cancel_x = g_msgbox.x + PE_MB_W / 2 + 8;
    } else {
        *ok_x = g_msgbox.x + (PE_MB_W - PE_MB_BTN_W) / 2;
        *cancel_x = 0;
    }
}

static void msgbox_paint(void) {
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    int32_t x = g_msgbox.x, y = g_msgbox.y;
    e->fb_fill((uint32_t)x, (uint32_t)y, PE_MB_W, PE_MB_H,
               0xF0F0F0);
    e->fb_fill((uint32_t)x, (uint32_t)y, PE_MB_W, 36, 0x2456A6);
    if (e->fb_text != NULL) {
        if (g_msgbox.caption[0] != '\0') {
            e->fb_text((uint32_t)(x + 8), (uint32_t)(y + 2),
                       g_msgbox.caption, 0xFFFFFF);
        }
        if (g_msgbox.text[0] != '\0') {
            e->fb_text((uint32_t)(x + 16), (uint32_t)(y + 52),
                       g_msgbox.text, 0xFFFFFF);
        }
    }
    int32_t ok_x, cancel_x, btn_y;
    msgbox_btn_rects(&ok_x, &cancel_x, &btn_y);
    const char *labels[2] = {"OK", "Cancel"};
    int32_t bx[2] = {ok_x, cancel_x};
    int nb = g_msgbox.has_cancel ? 2 : 1;
    for (int i = 0; i < nb; i++) {
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, PE_MB_BTN_W,
                   PE_MB_BTN_H, 0xE1E1E1);
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, PE_MB_BTN_W,
                   1, 0x808080);
        e->fb_fill((uint32_t)bx[i],
                   (uint32_t)(btn_y + PE_MB_BTN_H - 1),
                   PE_MB_BTN_W, 1, 0x808080);
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, 1,
                   PE_MB_BTN_H, 0x808080);
        e->fb_fill((uint32_t)(bx[i] + PE_MB_BTN_W - 1),
                   (uint32_t)btn_y, 1, PE_MB_BTN_H, 0x808080);
        if (e->fb_text != NULL) {
            size_t n = strlen(labels[i]);
            int32_t tx = bx[i] +
                         (PE_MB_BTN_W - (int32_t)n * 16) / 2;
            e->fb_text((uint32_t)tx, (uint32_t)(btn_y + 2),
                       labels[i], 0xFFFFFF);
        }
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* 箱を閉じる。下にあった窓は描き直させる (ユーザー窓は
 * dirty にして WM_PAINT を発生させ、コントロールは
 * その場で描き直す)。 */
static void msgbox_dismiss(int result) {
    g_msgbox.result = result;
    g_msgbox.done = 1;
    g_msgbox.armed = 0;
    const compat_ext_io *e = gui_ext();
    if (e != NULL && e->fb_fill != NULL) {
        e->fb_fill((uint32_t)g_msgbox.x, (uint32_t)g_msgbox.y,
                   PE_MB_W, PE_MB_H, 0x000000);
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].ctrl == PE_CTRL_NONE) {
            g_windows[i].dirty = 1;
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        ctrl_paint_slot(i);
    }
    if (e != NULL && e->fb_flush != NULL) {
        e->fb_flush();
    }
}

int pe_gui_msgbox_take(uint64_t *result) {
    if (!g_msgbox.active || !g_msgbox.done) {
        return 0;
    }
    *result = (uint64_t)g_msgbox.result;
    g_final_result = *result;
    g_msgbox.active = 0;
    g_msgbox.done = 0;
    return 1;
}

static void msgbox_input(const pe_input_event *ev) {
    if (ev->kind == PE_IN_KEY) {
        if (ev->up) {
            return; /* 解放では閉じない (段階 6) */
        }
        if (ev->vk == 0x0D) { /* Enter = 既定ボタン */
            msgbox_dismiss(1);
        } else if (ev->vk == 0x1B && g_msgbox.has_cancel) {
            msgbox_dismiss(2);
        }
        return;
    }
    if (ev->kind != PE_IN_MOUSE) {
        return;
    }
    int32_t ok_x, cancel_x, btn_y;
    msgbox_btn_rects(&ok_x, &cancel_x, &btn_y);
    int in_ok = ev->x >= ok_x && ev->x < ok_x + PE_MB_BTN_W &&
                ev->y >= btn_y && ev->y < btn_y + PE_MB_BTN_H;
    int in_cancel = g_msgbox.has_cancel &&
                    ev->x >= cancel_x &&
                    ev->x < cancel_x + PE_MB_BTN_W &&
                    ev->y >= btn_y && ev->y < btn_y + PE_MB_BTN_H;
    if ((ev->buttons & 1) != 0) {
        g_msgbox.armed = in_ok ? 1 : (in_cancel ? 2 : 0);
    } else {
        int armed = g_msgbox.armed;
        g_msgbox.armed = 0;
        if (armed == 1 && in_ok) {
            msgbox_dismiss(1);
        } else if (armed == 2 && in_cancel) {
            msgbox_dismiss(2);
        }
    }
}

/* ---- メニューとポップアップ (段階 5) ---- */

static int menu_index(uint64_t h) {
    if (h < PE_MENU_BASE || h >= PE_MENU_BASE + PE_MAX_MENUS) {
        return -1;
    }
    int i = (int)(h - PE_MENU_BASE);
    return g_menus[i].used ? i : -1;
}

static uint64_t menu_handle(int i) {
    return PE_MENU_BASE + (uint64_t)i;
}

/* 項目テキストの表示形を out (PE_MENU_TEXT_LEN バイト)
 * へ書き、ニーモニック文字の表示位置 (無ければ -1) を
 * 返す (段階 13)。'&' は次の文字をニーモニックとして
 * 解釈し、表示からは落とす。"&&" は '&' 1 文字として
 * 表示し、ニーモニックにはしない。末尾の単独の '&' は
 * 表示しない。ニーモニックになるのは最初の単独 '&'
 * だけ (後続の単独 '&' も表示からは落とす)。 */
static int menu_display_text(const pe_menu_item *it, char *out) {
    int n = 0, mpos = -1;
    const char *s = it->text;
    for (int i = 0; s[i] != '\0' && n < PE_MENU_TEXT_LEN - 1;
         i++) {
        if (s[i] == '&') {
            if (s[i + 1] == '&') {
                out[n++] = '&';
                i++;
                continue;
            }
            if (s[i + 1] == '\0') {
                break;
            }
            if (mpos < 0) {
                mpos = n;
            }
            continue; /* '&' 自体は表示しない */
        }
        out[n++] = s[i];
    }
    out[n] = '\0';
    return mpos;
}

/* ニーモニック文字 (英字は小文字化)。無ければ 0。 */
static int menu_item_mnemonic(const pe_menu_item *it) {
    char disp[PE_MENU_TEXT_LEN];
    int pos = menu_display_text(it, disp);
    if (pos < 0) {
        return 0;
    }
    char c = disp[pos];
    if (c >= 'A' && c <= 'Z') {
        c = (char)(c - 'A' + 'a');
    }
    return (uint8_t)c;
}

/* 項目の表示幅 (px)。テキストの送りは 1 文字 16px で、
 * 測るのは表示形 ('&' を除いた形) の長さ。 */
static int menu_text_w(const pe_menu_item *it) {
    char disp[PE_MENU_TEXT_LEN];
    menu_display_text(it, disp);
    return (int)strlen(disp) * 16;
}

static int menu_item_enabled(const pe_menu_item *it) {
    return (it->flags & (MF_GRAYED | MF_DISABLED)) == 0 &&
           (it->flags & MF_SEPARATOR) == 0;
}

/* オーナードロー項目か (段階 15)。区切り線は
 * MF_OWNERDRAW を付けても区切り線として扱う。 */
static int menu_item_od(const pe_menu_item *it) {
    return (it->flags & MF_OWNERDRAW) != 0 &&
           (it->flags & MF_SEPARATOR) == 0;
}

/* ポップアップ内の項目の高さ (段階 15): 測定済みの
 * オーナードロー項目は所有者の決めた高さ、それ以外は
 * 既定の行高。 */
static int menu_popup_item_h(const pe_menu *m, int i) {
    const pe_menu_item *it = &m->items[i];
    if (menu_item_od(it) && it->od_h > 0) {
        return it->od_h;
    }
    return PE_POPUP_ROW_H;
}

/* ポップアップ内の項目 i の上端 (階層のクライアント
 * 座標 = 階層原点からの相対)。 */
static int menu_popup_item_top(const pe_menu *m, int i) {
    int top = 2;
    for (int j = 0; j < i && j < m->count; j++) {
        top += menu_popup_item_h(m, j);
    }
    return top;
}

/* バー項目の幅: 測定済みのオーナードロー項目は
 * 所有者の決めた幅 (項目全体の幅)、それ以外は
 * テキスト幅 + 余白。 */
static int menu_bar_item_w(const pe_menu *m, int i) {
    const pe_menu_item *it = &m->items[i];
    if (menu_item_od(it) && it->od_w > 0) {
        return it->od_w;
    }
    return menu_text_w(it) + 16;
}

/* ポップアップ項目の幅の寄与 (ポップアップ全体の幅
 * 決め用): 測定済みのオーナードロー項目は所有者の
 * 幅、それ以外はテキスト幅 + 余白。 */
static int menu_popup_item_w(const pe_menu *m, int i) {
    const pe_menu_item *it = &m->items[i];
    if (menu_item_od(it) && it->od_w > 0) {
        return it->od_w;
    }
    return menu_text_w(it) + 40;
}

/* バーの項目 i の左端 (窓クライアント座標) と幅。 */
static void menu_bar_item_geom(pe_window *w, int i, int32_t *x,
                               uint32_t *iw) {
    pe_menu *m = &g_menus[w->menu];
    int32_t acc = 0;
    for (int j = 0; j < i && j < m->count; j++) {
        acc += menu_bar_item_w(m, j);
    }
    *x = acc;
    *iw = (uint32_t)menu_bar_item_w(m, i);
}

/* メニューバーを描く (窓のクライアント上端 24px)。 */
static void menu_paint_bar(int wi) {
    pe_window *w = &g_windows[wi];
    if (!w->used || !w->visible || w->menu < 0 ||
        w->parent >= 0) {
        return;
    }
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    gui_fill(w, 0, 0, w->w, PE_MENUBAR_H, 0xF0F0F0);
    gui_fill(w, 0, PE_MENUBAR_H - 1, w->w, 1, 0x808080);
    pe_menu *m = &g_menus[w->menu];
    for (int i = 0; i < m->count; i++) {
        int32_t ix;
        uint32_t iw;
        menu_bar_item_geom(w, i, &ix, &iw);
        if (menu_item_od(&m->items[i])) {
            /* オーナードロー項目はホストでは描かず、
             * 描画待ちの印だけ立てる (段階 15)。押下中
             * の見た目 (ポップアップが開いているか) も
             * ODS_SELECTED で所有者が描く。 */
            w->menu_od_mask |= (1u << i);
            continue;
        }
        if (g_popup.open && g_popup.bar_win == wi &&
            g_popup.bar_item == i) {
            gui_fill(w, ix, 0, iw, PE_MENUBAR_H - 1, 0xD4D4D4);
        }
        if (e->fb_text != NULL &&
            m->items[i].text[0] != '\0') {
            uint32_t col = menu_item_enabled(&m->items[i]) ||
                                   m->items[i].sub >= 0
                               ? 0xFFFFFF
                               : 0x808080;
            /* 表示形 ('&' を落とした形) を描き、
             * ニーモニック文字には下線を引く
             * (段階 13)。下線は文字セルの下 2 行、
             * 文字と同じ色。 */
            char disp[PE_MENU_TEXT_LEN];
            int mpos = menu_display_text(&m->items[i], disp);
            gui_text(w, ix + 8, 2, disp, col);
            if (mpos >= 0) {
                gui_fill(w, ix + 8 + mpos * 12, 2 + 12, 10,
                         2, col);
            }
        }
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* ゲストの描画で上書きされたバーを戻す (EndPaint 等から)。 */
static void menu_repaint_window(int wi) {
    if (g_windows[wi].used && g_windows[wi].menu >= 0) {
        menu_paint_bar(wi);
    }
}

static void popup_size(int menu_slot, uint32_t *pw, uint32_t *ph) {
    pe_menu *m = &g_menus[menu_slot];
    int w = 120;
    int h = 4;
    for (int i = 0; i < m->count; i++) {
        int tw = menu_popup_item_w(m, i);
        if (tw > w) {
            w = tw;
        }
        h += menu_popup_item_h(m, i);
    }
    if (w > COMPAT_FB_WIDTH) {
        w = COMPAT_FB_WIDTH;
    }
    *pw = (uint32_t)w;
    *ph = (uint32_t)h;
}

static void popup_paint_level(int li) {
    pe_popup_level *l = &g_popup.lv[li];
    pe_menu *m = &g_menus[l->menu];
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    e->fb_fill((uint32_t)l->x, (uint32_t)l->y, l->w, l->h,
               0xF0F0F0);
    e->fb_fill((uint32_t)l->x, (uint32_t)l->y, l->w, 1, 0x808080);
    e->fb_fill((uint32_t)l->x, (uint32_t)(l->y + (int32_t)l->h - 1),
               l->w, 1, 0x808080);
    e->fb_fill((uint32_t)l->x, (uint32_t)l->y, 1, l->h, 0x808080);
    e->fb_fill((uint32_t)(l->x + (int32_t)l->w - 1),
               (uint32_t)l->y, 1, l->h, 0x808080);
    for (int i = 0; i < m->count; i++) {
        pe_menu_item *it = &m->items[i];
        int ih = menu_popup_item_h(m, i);
        int32_t y0 = l->y + menu_popup_item_top(m, i);
        if ((it->flags & MF_SEPARATOR) != 0) {
            e->fb_fill((uint32_t)(l->x + 4),
                       (uint32_t)(y0 + ih / 2),
                       l->w - 8, 1, 0x808080);
            continue;
        }
        if (menu_item_od(it)) {
            /* オーナードロー項目はホストでは描かず、
             * 描画待ちの印だけ立てる (段階 15)。
             * チェック印・矢印・強調の地も含めて
             * 所有者が WM_DRAWITEM で描く。 */
            l->od_mask |= (1u << i);
            continue;
        }
        int hot = (l->hot == i) && menu_item_enabled(it);
        if (hot) {
            e->fb_fill((uint32_t)(l->x + 2), (uint32_t)y0,
                       l->w - 4, (uint32_t)ih, 0x2456A6);
        }
        if ((it->flags & MF_CHECKED) != 0) {
            e->fb_fill((uint32_t)(l->x + 5),
                       (uint32_t)(y0 + 7), 8, 8,
                       hot ? 0xFFFFFF : 0x000000);
        }
        if (e->fb_text != NULL && it->text[0] != '\0') {
            uint32_t col = menu_item_enabled(it) ? 0xFFFFFF
                                                 : 0x808080;
            /* 表示形を描き、ニーモニック文字には
             * 下線を引く (段階 13、バーと同じ流儀)。 */
            char disp[PE_MENU_TEXT_LEN];
            int mpos = menu_display_text(it, disp);
            e->fb_text((uint32_t)(l->x + 20), (uint32_t)(y0 + 2),
                       disp, col);
            if (mpos >= 0) {
                e->fb_fill((uint32_t)(l->x + 20 + mpos * 12),
                           (uint32_t)(y0 + 2 + 12), 10, 2, col);
            }
            if (it->sub >= 0) {
                e->fb_text((uint32_t)(l->x + (int32_t)l->w - 18),
                           (uint32_t)(y0 + 2), ">", col);
            }
        }
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* 開いている階層を全部描き直す (ゲストの再描画で
 * 上書きされたときの復旧用。EndPaint からも使う)。 */
static void popup_repaint_levels(void) {
    if (!g_popup.open) {
        return;
    }
    for (int li = 0; li < g_popup.n; li++) {
        popup_paint_level(li);
    }
}

/* ポップアップの消去と下地の描き直し (popup_close と
 * 階層を戻す処理で共用)。(x0,y0)-(x1,y1) を黒で消し、
 * 窓を dirty にして描き直させ、コントロールとバーを
 * 描き直し、残っている階層があれば最後に描き直す
 * (階層が一番手前に来るように)。 */
static void popup_repaint_under(int32_t x0, int32_t y0,
                                int32_t x1, int32_t y1,
                                int bar_win) {
    const compat_ext_io *e = gui_ext();
    if (e != NULL && e->fb_fill != NULL && x1 > x0 &&
        y1 > y0) {
        e->fb_fill((uint32_t)x0, (uint32_t)y0,
                   (uint32_t)(x1 - x0), (uint32_t)(y1 - y0),
                   0x000000);
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].ctrl == PE_CTRL_NONE) {
            g_windows[i].dirty = 1;
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        ctrl_paint_slot(i);
        menu_repaint_window(i);
    }
    if (bar_win >= 0) {
        menu_repaint_window(bar_win);
    }
    popup_repaint_levels();
    if (e != NULL && e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* 最前面の階層だけを閉じる (段階 13: Esc / Left)。
 * 残りの階層は開いたままにする。 */
static void popup_pop_level(void) {
    if (!g_popup.open || g_popup.n <= 0) {
        return;
    }
    pe_popup_level *l = &g_popup.lv[g_popup.n - 1];
    int32_t x0 = l->x, y0 = l->y;
    int32_t x1 = l->x + (int32_t)l->w;
    int32_t y1 = l->y + (int32_t)l->h;
    int bar_win = g_popup.bar_win;
    g_popup.n--;
    if (g_popup.n == 0) {
        g_popup.open = 0;
        g_popup.bar_win = -1;
        g_popup.bar_item = -1;
    }
    popup_repaint_under(x0, y0, x1, y1, bar_win);
}

/* ポップアップを閉じる。下にあった領域は黒で消し、窓を
 * dirty にして描き直させる (MessageBox と同じ流儀)。 */
static void popup_close(int repaint) {
    if (!g_popup.open) {
        return;
    }
    int32_t x0 = g_popup.lv[0].x, y0 = g_popup.lv[0].y;
    int32_t x1 = x0, y1 = y0;
    for (int li = 0; li < g_popup.n; li++) {
        pe_popup_level *l = &g_popup.lv[li];
        if (l->x < x0) {
            x0 = l->x;
        }
        if (l->y < y0) {
            y0 = l->y;
        }
        if (l->x + (int32_t)l->w > x1) {
            x1 = l->x + (int32_t)l->w;
        }
        if (l->y + (int32_t)l->h > y1) {
            y1 = l->y + (int32_t)l->h;
        }
    }
    int bar_win = g_popup.bar_win;
    g_popup.open = 0;
    g_popup.n = 0;
    g_popup.bar_win = -1;
    g_popup.bar_item = -1;
    if (!repaint) {
        return;
    }
    popup_repaint_under(x0, y0, x1, y1, bar_win);
}

/* ポップアップの階層を 1 つ開く (li は開く先の階層)。 */
static void popup_open_level(int li, int menu_slot, int32_t x,
                             int32_t y) {
    uint32_t pw, ph;
    popup_size(menu_slot, &pw, &ph);
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (x + (int32_t)pw > COMPAT_FB_WIDTH) {
        x = COMPAT_FB_WIDTH - (int32_t)pw;
    }
    if (y + (int32_t)ph > COMPAT_FB_HEIGHT) {
        y = COMPAT_FB_HEIGHT - (int32_t)ph;
    }
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    pe_popup_level *l = &g_popup.lv[li];
    l->menu = menu_slot;
    l->x = x;
    l->y = y;
    l->w = pw;
    l->h = ph;
    l->hot = -1;
    l->od_mask = 0;
    l->od_sel_mask = 0;
    g_popup.n = li + 1;
    g_popup.open = 1;
    /* メニュー DC の状態はポップアップを開くたびに
     * 既定へ戻す (段階 15)。 */
    g_menu_dc_win.text_color = 0x000000;
    g_menu_dc_win.bk_color = 0xFFFFFF;
    g_menu_dc_win.pen = 0;
    g_menu_dc_win.brush = 0;
    g_menu_dc_win.font = 0;
    popup_paint_level(li);
}

/* コマンド項目の確定: WM_COMMAND を送るか、
 * TrackPopupMenu の結果にする。 */
static void popup_command(uint32_t id) {
    int owner = g_popup.owner;
    int track = g_popup.track;
    uint32_t tflags = g_popup.track_flags;
    popup_close(1);
    if (track) {
        if ((tflags & TPM_RETURNCMD) != 0) {
            g_popup.result = (int32_t)id;
        } else {
            if ((tflags & TPM_NONOTIFY) == 0 && owner >= 0 &&
                g_windows[owner].used) {
                queue_push(win_hwnd(owner), WM_COMMAND, id, 0,
                           0);
            }
            g_popup.result = 1;
        }
        g_popup.done = 1;
        return;
    }
    if (owner >= 0 && g_windows[owner].used) {
        queue_push(win_hwnd(owner), WM_COMMAND, id, 0, 0);
    }
}

static void popup_activate(int li, int ii) {
    pe_popup_level *l = &g_popup.lv[li];
    pe_menu *m = &g_menus[l->menu];
    if (ii < 0 || ii >= m->count) {
        return;
    }
    pe_menu_item *it = &m->items[ii];
    if (!menu_item_enabled(it)) {
        return;
    }
    if (it->sub >= 0) {
        if (li + 1 >= PE_POPUP_LEVELS) {
            /* 階層の上限 (段階 13): 開かず、理由は
             * 最後のエラー 87 で追えるようにする
             * (可視的な失敗)。 */
            g_last_error = 87;
            return;
        }
        if (g_popup.n > li + 1) {
            /* この階層より深く開いている分は先に
             * 消す (残像が残らないように)。 */
            int32_t x0 = g_popup.lv[li + 1].x;
            int32_t y0 = g_popup.lv[li + 1].y;
            int32_t x1 = x0, y1 = y0;
            for (int k = li + 1; k < g_popup.n; k++) {
                pe_popup_level *d = &g_popup.lv[k];
                if (d->x < x0) {
                    x0 = d->x;
                }
                if (d->y < y0) {
                    y0 = d->y;
                }
                if (d->x + (int32_t)d->w > x1) {
                    x1 = d->x + (int32_t)d->w;
                }
                if (d->y + (int32_t)d->h > y1) {
                    y1 = d->y + (int32_t)d->h;
                }
            }
            int bar_win = g_popup.bar_win;
            g_popup.n = li + 1;
            popup_repaint_under(x0, y0, x1, y1, bar_win);
        }
        int32_t sx = l->x + (int32_t)l->w - 4;
        int32_t sy = l->y + menu_popup_item_top(m, ii);
        popup_open_level(li + 1, it->sub, sx, sy);
        return;
    }
    popup_command(it->id);
}

/* 点が階層 li の中なら項目番号を返す (区切り等も含む)。
 * 階層の外は -2、内側だが行でない場所は -1。 */
static int popup_hit(int li, int32_t x, int32_t y) {
    pe_popup_level *l = &g_popup.lv[li];
    if (x < l->x || x >= l->x + (int32_t)l->w || y < l->y ||
        y >= l->y + (int32_t)l->h) {
        return -2;
    }
    pe_menu *m = &g_menus[l->menu];
    int ry = (int)(y - l->y);
    for (int i = 0; i < m->count; i++) {
        int top = menu_popup_item_top(m, i);
        if (ry >= top && ry < top + menu_popup_item_h(m, i)) {
            return i;
        }
    }
    return -1;
}

int menu_bar_click(int wi, int32_t x);
static void menu_bar_activate(int wi, int idx);

/* 入力イベントからニーモニック照合用の文字 (英字は
 * 小文字) を取り出す。対象外のキーは 0 (段階 13)。 */
static int ev_mnemonic_char(const pe_input_event *ev) {
    uint32_t c = ev->ch;
    if (c == 0) {
        c = ev->vk;
    }
    if (c >= 'A' && c <= 'Z') {
        return (int)(c - 'A' + 'a');
    }
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
        return (int)c;
    }
    return 0;
}

/* 強調 (hot) だけが変わったときの再描画 (段階 15)。
 * ホスト描画項目は従来どおり階層ごと描き直すが、
 * オーナードロー項目については、まだ描かれていない
 * 項目 (DRAWENTIRE 待ち) を除き、状態の変わった
 * 2 項目だけに ODA_SELECT の印を残す。 */
static void popup_hot_repaint(int li, int old_hot, int new_hot) {
    pe_popup_level *l = &g_popup.lv[li];
    uint32_t before = l->od_mask;
    popup_paint_level(li);
    pe_menu *m = &g_menus[l->menu];
    for (int i = 0; i < m->count; i++) {
        if (!menu_item_od(&m->items[i])) {
            continue;
        }
        if ((before & (1u << i)) == 0) {
            l->od_mask &= ~(1u << i);
            if (i == old_hot || i == new_hot) {
                l->od_sel_mask |= (1u << i);
            }
        }
    }
}

static void popup_input(const pe_input_event *ev) {
    if (ev->kind == PE_IN_KEY) {
        if (ev->up) {
            return; /* 解放は無視 (段階 6) */
        }
        if (ev->vk == 0x1B) { /* Escape */
            if (g_popup.n > 1) {
                /* 段階 13: 1 階層だけ戻る。 */
                popup_pop_level();
                return;
            }
            /* 最後の階層: 全部閉じる (取り消し)。 */
            int track = g_popup.track;
            popup_close(1);
            if (track) {
                g_popup.result = 0;
                g_popup.done = 1;
            }
            return;
        }
        int li = g_popup.n - 1;
        if (li < 0) {
            return;
        }
        pe_popup_level *l = &g_popup.lv[li];
        pe_menu *m = &g_menus[l->menu];
        if (ev->vk == 0x25 && g_popup.n > 1) { /* Left */
            popup_pop_level();
            return;
        }
        if (ev->vk == 0x27) { /* Right: サブメニューを開く */
            if (l->hot >= 0 && l->hot < m->count &&
                m->items[l->hot].sub >= 0 &&
                menu_item_enabled(&m->items[l->hot])) {
                popup_activate(li, l->hot);
            }
            return;
        }
        if (ev->vk == 0x28 || ev->vk == 0x26) { /* Down / Up */
            int dir = (ev->vk == 0x28) ? 1 : -1;
            int cur = l->hot;
            for (int step = 0; step < m->count; step++) {
                cur += dir;
                if (cur < 0) {
                    cur = m->count - 1;
                }
                if (cur >= m->count) {
                    cur = 0;
                }
                if (menu_item_enabled(&m->items[cur])) {
                    break;
                }
            }
            if (cur >= 0 && cur < m->count &&
                menu_item_enabled(&m->items[cur])) {
                int old_hot = l->hot;
                l->hot = cur;
                popup_hot_repaint(li, old_hot, cur);
            }
            return;
        }
        if (ev->vk == 0x0D && l->hot >= 0) { /* Enter */
            popup_activate(li, l->hot);
            return;
        }
        /* ニーモニック (段階 13): 文字キーは最前面の
         * 階層の項目と照合する (Alt の有無によらない)。
         * 合う項目があれば開く / 実行し、無ければ
         * 何もしない (どちらも消費する)。 */
        int mc = ev_mnemonic_char(ev);
        if (mc != 0) {
            for (int i = 0; i < m->count; i++) {
                if (menu_item_enabled(&m->items[i]) &&
                    menu_item_mnemonic(&m->items[i]) == mc) {
                    popup_activate(li, i);
                    break;
                }
            }
        }
        return;
    }
    if (ev->kind != PE_IN_MOUSE) {
        return;
    }
    g_mouse_x = ev->x;
    g_mouse_y = ev->y;
    uint32_t prev = g_mouse_buttons;
    int down_edge = (ev->buttons & 1) && !(prev & 1);
    g_mouse_buttons = ev->buttons;
    if (!down_edge) {
        /* 移動: 最前面の階層の強調を追随させる。 */
        for (int li = g_popup.n - 1; li >= 0; li--) {
            int hit = popup_hit(li, ev->x, ev->y);
            if (hit != -2) {
                if (g_popup.lv[li].hot != hit) {
                    int old_hot = g_popup.lv[li].hot;
                    g_popup.lv[li].hot = hit;
                    popup_hot_repaint(li, old_hot, hit);
                }
                return;
            }
        }
        return;
    }
    for (int li = g_popup.n - 1; li >= 0; li--) {
        int hit = popup_hit(li, ev->x, ev->y);
        if (hit != -2) {
            if (hit >= 0) {
                popup_activate(li, hit);
            }
            return;
        }
    }
    /* ポップアップの外: バーの別項目なら切り替え、それ
     * 以外は閉じる (TrackPopupMenu は取り消しになる)。 */
    if (g_popup.bar_win >= 0) {
        pe_window *w = &g_windows[g_popup.bar_win];
        if (w->used && ev->x >= w->x &&
            ev->x < w->x + (int32_t)w->w && ev->y >= w->y &&
            ev->y < w->y + PE_MENUBAR_H) {
            menu_bar_click(g_popup.bar_win, ev->x);
            return;
        }
    }
    int track = g_popup.track;
    popup_close(1);
    if (track) {
        g_popup.result = 0;
        g_popup.done = 1;
    }
}

/* 点がどれかのトップレベル窓のメニューバー帯にあるか。
 * あれば窓スロットを返す (重なり順で一番手前のもの)。 */
static int menu_bar_hit(int32_t x, int32_t y) {
    int best = -1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (!w->used || !w->visible || w->parent >= 0 ||
            w->menu < 0) {
            continue;
        }
        if ((w->ex_style & WS_EX_TRANSPARENT) != 0) {
            continue; /* バーも素通り (段階 15) */
        }
        if (x >= w->x && x < w->x + (int32_t)w->w &&
            y >= w->y && y < w->y + PE_MENUBAR_H) {
            if (best < 0 || win_occludes(i, best)) {
                best = i;
            }
        }
    }
    return best;
}

/* バーのクリック: ポップアップ項目は開閉し、コマンド
 * 項目はその場で WM_COMMAND を送る。 */
int menu_bar_click(int wi, int32_t x) {
    pe_window *w = &g_windows[wi];
    if (!w->used || w->menu < 0) {
        return 0;
    }
    pe_menu *m = &g_menus[w->menu];
    int32_t rel = x - w->x;
    int idx = -1;
    int32_t acc = 0;
    for (int i = 0; i < m->count; i++) {
        int32_t iw = menu_bar_item_w(m, i);
        if (rel >= acc && rel < acc + iw) {
            idx = i;
            break;
        }
        acc += iw;
    }
    if (idx < 0) {
        if (g_popup.open && g_popup.bar_win == wi) {
            popup_close(1);
        }
        return 1;
    }
    menu_bar_activate(wi, idx);
    return 1;
}

/* バーの項目 idx を実行する (クリックと Alt+文字キー
 * で共用、段階 13)。ポップアップ項目は開閉し、
 * コマンド項目はその場で WM_COMMAND を送る。 */
static void menu_bar_activate(int wi, int idx) {
    pe_window *w = &g_windows[wi];
    pe_menu *m = &g_menus[w->menu];
    pe_menu_item *it = &m->items[idx];
    if (it->sub >= 0) {
        if (g_popup.open && g_popup.bar_win == wi &&
            g_popup.bar_item == idx) {
            popup_close(1);
            return;
        }
        if (g_popup.open) {
            popup_close(1);
        }
        int32_t acc;
        uint32_t iw;
        menu_bar_item_geom(w, idx, &acc, &iw);
        g_popup.owner = wi;
        g_popup.bar_win = wi;
        g_popup.bar_item = idx;
        g_popup.track = 0;
        g_popup.done = 0;
        popup_open_level(0, it->sub, w->x + acc,
                         w->y + PE_MENUBAR_H);
        menu_paint_bar(wi);
        return;
    }
    if (!menu_item_enabled(it)) {
        return;
    }
    if (g_popup.open) {
        popup_close(1);
    }
    queue_push(win_hwnd(wi), WM_COMMAND, it->id, 0, 0);
}

static int nav_root(int slot);

/* Alt+文字キー (段階 13): フォーカスの属するトップ
 * レベル窓のメニューバーで、ニーモニックが合う項目を
 * 実行する。WM_SYSKEYDOWN は無いのでゲストへは
 * 届けない (pe_gui_push_input が消費する)。 */
static void menu_alt_key(const pe_input_event *ev) {
    int mc = ev_mnemonic_char(ev);
    if (mc == 0) {
        return;
    }
    int f = (g_focus_win >= 0 && g_windows[g_focus_win].used)
                ? g_focus_win
                : g_active_win;
    if (f < 0 || !g_windows[f].used) {
        return;
    }
    int root = nav_root(f);
    if (root < 0 || g_windows[root].parent >= 0 ||
        g_windows[root].menu < 0) {
        return;
    }
    pe_menu *m = &g_menus[g_windows[root].menu];
    for (int i = 0; i < m->count; i++) {
        if (menu_item_mnemonic(&m->items[i]) == mc) {
            menu_bar_activate(root, i);
            return;
        }
    }
}

int pe_gui_popup_take(uint64_t *result) {
    if (g_popup.track && g_popup.done) {
        *result = (uint64_t)(uint32_t)g_popup.result;
        g_final_result = *result;
        g_popup.track = 0;
        g_popup.done = 0;
        return 1;
    }
    /* メニューのオーナードロー描画待ち (段階 15):
     * ポップアップが開いている間は、入力待ちの合間に
     * WM_DRAWITEM の連鎖を届ける (完了後はまた
     * ポップアップ待ちへ戻る)。待ちの文脈では枠は
     * 積まれていないので CALL_AGAIN で届ける
     * (DIALOGBOX と同じ流儀)。 */
    if (g_popup.track && g_popup.open && !g_od_active &&
        menu_od_start_next(0, OD_CTX_POPUPMENU)) {
        g_yield = PE_GUI_Y_CALL_AGAIN;
        return 0;
    }
    return 0;
}

/* ---- COMBOBOX (段階 10) ----
 *
 * 項目の保管と選択は LISTBOX と同じ部品 (lb_items /
 * lb_count / lb_sel / lb_top、上限も同じ 32 項目 x
 * 48 文字) を使い、表示文字列は title、編集部の
 * キャレットと選択は EDIT と同じ部品 (caret /
 * sel_lo / sel_hi / ed_limit) を使う。種別は style
 * 下位 2 ビット: SIMPLE は編集部の下に一覧が常時
 * 出て、DROPDOWN / DROPDOWNLIST はボタンで一覧を
 * 出し入れする。ドロップ中の一覧は g_cbdrop が持ち、
 * 入力の独占と描き直しはポップアップメニューと
 * 同じ流儀。通知は WM_COMMAND で親へ (CBN_*)。 */

/* 親へ通知コードを送る。 */
static void cb_notify(int wi, uint32_t code) {
    pe_window *w = &g_windows[wi];
    if (w->parent >= 0 && g_windows[w->parent].used) {
        uint64_t wp = ((uint64_t)code << 16) |
                      (w->ctrl_id & 0xFFFFu);
        queue_push(win_hwnd(w->parent), WM_COMMAND, wp,
                   win_hwnd(wi), 0);
    }
}

/* 選択が見えるように表示先頭を調整する (SIMPLE の
 * 常時一覧と、ドロップ時の初期位置決め用)。SIMPLE は
 * 段階 16 で項目ごとの高さ (累積 px) で判定する。
 * ドロップ側は行数 (最大表示行数) のまま: 実際の高さ
 * は cb_drop_open が開くときに px で合わせ直す。 */
static void cb_ensure_visible(pe_window *w) {
    if (w->lb_sel < 0) {
        return;
    }
    if (w->lb_sel < w->lb_top) {
        w->lb_top = w->lb_sel;
    }
    if ((w->style & 3u) == CBS_SIMPLE) {
        int avail = (int32_t)w->h - PE_CB_EDIT_H - 2;
        while (w->lb_top < w->lb_sel &&
               lb_y_off(w, w->lb_sel) +
                           lb_h_at(w, w->lb_sel) >
                       avail) {
            w->lb_top++;
        }
    } else {
        if (w->lb_sel >= w->lb_top + PE_CB_MAX_ROWS) {
            w->lb_top = w->lb_sel - PE_CB_MAX_ROWS + 1;
        }
    }
    if (w->lb_top < 0) {
        w->lb_top = 0;
    }
}

/* 選択を変え、表示文字列を選択項目へ同期する。
 * notify が真で項目が選ばれたら CBN_SELCHANGE を
 * 親へ送る。 */
static void cb_set_sel(int wi, int idx, int notify) {
    pe_window *w = &g_windows[wi];
    if (idx < -1 || idx >= w->lb_count) {
        return;
    }
    int old = w->lb_sel;
    w->lb_sel = idx;
    if (idx >= 0) {
        size_t n = strlen(w->lb_items[idx]);
        memcpy(w->title, w->lb_items[idx], n + 1);
    } else if ((w->style & 3u) == CBS_DROPDOWNLIST) {
        w->title[0] = '\0';
    }
    w->caret = (int)strlen(w->title);
    w->sel_lo = w->sel_hi = w->caret;
    cb_ensure_visible(w);
    if (win_is_owner_draw(w) &&
        (w->style & 3u) == CBS_SIMPLE) {
        /* オーナードロー (段階 14): 一覧の項目は
         * ゲストが描く。編集部の表示は下の通常描画
         * (ctrl_paint_slot) が担うので、印と併用する。
         * DROPDOWNLIST の表示部の印は ctrl_paint_slot
         * が立て、ドロップ中の一覧の印は cb_drop 側が
         * 立てる (段階 16)。 */
        if (old >= 0 && old != idx) {
            w->od_sel_mask |= (1u << old);
        }
        if (idx >= 0) {
            w->od_sel_mask |= (1u << idx);
        }
    }
    ctrl_paint_slot(wi);
    if (notify && idx >= 0) {
        cb_notify(wi, CBN_SELCHANGE);
    }
}

/* 項目を at へ挿入する (上限・範囲の検査込み)。
 * 成功したら挿入位置、失敗したら -1。 */
static int cb_insert_at(pe_window *w, int at,
                        const char *item) {
    if (at < 0 || at > w->lb_count ||
        w->lb_count >= PE_LB_MAX_ITEMS) {
        return -1;
    }
    for (int k = w->lb_count; k > at; k--) {
        memcpy(w->lb_items[k], w->lb_items[k - 1],
               PE_LB_ITEM_LEN);
        w->lb_data[k] = w->lb_data[k - 1];
    }
    size_t il = strlen(item);
    memcpy(w->lb_items[at], item, il + 1);
    w->lb_data[at] = 0;
    w->lb_count++;
    lb_after_insert(w, at);
    if (w->lb_sel >= at) {
        w->lb_sel++;
    }
    return at;
}

/* CBS_SORT の並び順 (英字の大文字小文字を区別しない)。 */
static int cb_item_cmp(const char *a, const char *b) {
    while (*a != '\0' && *b != '\0') {
        char ca = *a, cb = *b;
        if (ca >= 'a' && ca <= 'z') {
            ca = (char)(ca - 'a' + 'A');
        }
        if (cb >= 'a' && cb <= 'z') {
            cb = (char)(cb - 'a' + 'A');
        }
        if (ca != cb) {
            return (ca < cb) ? -1 : 1;
        }
        a++;
        b++;
    }
    if (*a == *b) {
        return 0;
    }
    return (*a == '\0') ? -1 : 1;
}

/* 項目文字列の検索 (段階 12)。start の次の項目から
 * 探し始め、末尾まで行ったら先頭へ回って start の
 * 項目までを探す (実物と同じ回り込み。start = -1
 * なら先頭から)。exact が真なら完全一致、偽なら
 * 前方一致。どちらも英字の大文字小文字を区別しない。
 * 見つからなければ -1。 */
static int lb_str_find(const pe_window *w, int start,
                       const char *pat, int exact) {
    if (w->lb_count <= 0 || start < -1 ||
        start >= w->lb_count) {
        return -1;
    }
    int first = start + 1;
    if (first >= w->lb_count) {
        first = 0;
    }
    for (int n = 0; n < w->lb_count; n++) {
        int idx = first + n;
        if (idx >= w->lb_count) {
            idx -= w->lb_count;
        }
        const char *it = w->lb_items[idx];
        int hit;
        if (exact) {
            hit = (cb_item_cmp(it, pat) == 0);
        } else {
            hit = 1;
            const char *a = it;
            const char *b = pat;
            while (*b != '\0') {
                char ca = *a, cb = *b;
                if (ca >= 'a' && ca <= 'z') {
                    ca = (char)(ca - 'a' + 'A');
                }
                if (cb >= 'a' && cb <= 'z') {
                    cb = (char)(cb - 'a' + 'A');
                }
                if (ca != cb) {
                    hit = 0;
                    break;
                }
                a++;
                b++;
            }
        }
        if (hit) {
            return idx;
        }
    }
    return -1;
}

/* ドロップ一覧を描く (ポップアップと同じ直接描画)。 */
static void cb_drop_paint(void) {
    if (!g_cbdrop.open) {
        return;
    }
    pe_window *w = &g_windows[g_cbdrop.win];
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    int32_t x = g_cbdrop.x, y = g_cbdrop.y;
    uint32_t dw = g_cbdrop.w, dh = g_cbdrop.h;
    e->fb_fill((uint32_t)x, (uint32_t)y, dw, dh,
               ctrl_dim(w, 0xFFFFFF, 0xF0F0F0));
    e->fb_fill((uint32_t)x, (uint32_t)y, dw, 1, 0x808080);
    e->fb_fill((uint32_t)x, (uint32_t)(y + (int32_t)dh - 1),
               dw, 1, 0x808080);
    e->fb_fill((uint32_t)x, (uint32_t)y, 1, dh, 0x808080);
    e->fb_fill((uint32_t)(x + (int32_t)dw - 1),
               (uint32_t)y, 1, dh, 0x808080);
    /* 段階 16: 項目ごとの高さで累積する (固定高・
     * ホスト描画では従来と一致)。 */
    int fit = lb_fit_count(w, (int32_t)dh - 2);
    int od = win_is_owner_draw(w);
    int32_t ycur = y + 1;
    for (int r = 0; r < fit; r++) {
        int idx = w->lb_top + r;
        if (idx >= w->lb_count) {
            break;
        }
        int ih = lb_h_at(w, idx);
        if (od) {
            /* オーナードロー (段階 16): 項目はゲストが
             * 描く。ここは入力・描画の文脈なので印だけ
             * 立て、配送は待ち文脈の連鎖に任せる。 */
            g_cbdrop.od_mask |= (1u << idx);
            ycur += ih;
            continue;
        }
        if (idx == g_cbdrop.hot) {
            e->fb_fill((uint32_t)(x + 1), (uint32_t)ycur,
                       dw - 2, (uint32_t)(ih - 1),
                       0x2456A6);
        }
        if (e->fb_text != NULL) {
            /* 一覧の幅で切り取る (LISTBOX と同じ)。 */
            char buf[PE_LB_ITEM_LEN];
            size_t n = strlen(w->lb_items[idx]);
            size_t maxch = (dw >= 8) ? (dw - 8) / 16 : 0;
            if (n > maxch) {
                n = maxch;
            }
            memcpy(buf, w->lb_items[idx], n);
            buf[n] = '\0';
            if (n > 0) {
                e->fb_text((uint32_t)(x + 4),
                           (uint32_t)(ycur + 1), buf,
                           0xFFFFFF);
            }
        }
        ycur += ih;
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* ドロップを閉じる。mode: 0 = 通知は CBN_CLOSEUP
 * だけ、1 = 確定 (CBN_SELENDOK → CBN_CLOSEUP)、
 * 2 = 取消 (CBN_SELENDCANCEL → CBN_CLOSEUP)。
 * 下にあった領域の描き直しは popup_close と同じ
 * 流儀。 */
static void cb_drop_close(int mode) {
    if (!g_cbdrop.open) {
        return;
    }
    int wi = g_cbdrop.win;
    int32_t x = g_cbdrop.x, y = g_cbdrop.y;
    uint32_t dw = g_cbdrop.w, dh = g_cbdrop.h;
    g_cbdrop.open = 0;
    g_cbdrop.win = -1;
    g_cbdrop.hot = -1;
    g_cbdrop.press = -1;
    /* 閉じた一覧の描画待ちは破棄する (段階 16)。 */
    g_cbdrop.od_mask = 0;
    g_cbdrop.od_sel_mask = 0;
    const compat_ext_io *e = gui_ext();
    if (e != NULL && e->fb_fill != NULL) {
        e->fb_fill((uint32_t)x, (uint32_t)y, dw, dh,
                   0x000000);
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].ctrl == PE_CTRL_NONE) {
            g_windows[i].dirty = 1;
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        ctrl_paint_slot(i);
        menu_repaint_window(i);
    }
    if (e != NULL && e->fb_flush != NULL) {
        e->fb_flush();
    }
    if (wi >= 0 && g_windows[wi].used) {
        if (mode == 1) {
            cb_notify(wi, CBN_SELENDOK);
        } else if (mode == 2) {
            cb_notify(wi, CBN_SELENDCANCEL);
        }
        cb_notify(wi, CBN_CLOSEUP);
    }
}

/* ドロップ一覧の配置 (リスト部分のみ) を計算する。
 * cb_drop_open と CB_GETDROPPEDCONTROLRECT で共用
 * する (段階 13: 返す矩形が実際に開く矩形と一致する
 * ように、計算は 1 か所だけに置く)。 */
static void cb_drop_geom(const pe_window *w, int32_t *ox,
                         int32_t *oy, uint32_t *ow,
                         uint32_t *oh) {
    int rows = w->lb_count;
    if (rows > PE_CB_MAX_ROWS) {
        rows = PE_CB_MAX_ROWS;
    }
    if (rows < 1) {
        rows = 1;
    }
    /* 段階 16: 先頭 rows 件の高さの合計で決める
     * (固定高では従来と一致)。 */
    int32_t dh = 2;
    for (int r = 0; r < rows; r++) {
        dh += lb_h_at(w, r);
    }
    /* 作成時の高さが編集部より大きければ、その分を
     * 一覧の高さの上限として使う (実物と同じ)。 */
    int32_t cap = (int32_t)w->h - PE_CB_EDIT_H;
    if (cap >= lb_h_at(w, 0) + 2 && dh > cap) {
        dh = cap;
    }
    int32_t x = w->x;
    int32_t y = w->y + PE_CB_EDIT_H;
    if (x < 0) {
        x = 0;
    }
    if (x + (int32_t)w->w > COMPAT_FB_WIDTH) {
        x = COMPAT_FB_WIDTH - (int32_t)w->w;
    }
    if (x < 0) {
        x = 0;
    }
    if (y + dh > COMPAT_FB_HEIGHT) {
        /* 下に収まらなければ上へ開く。 */
        y = w->y - dh;
        if (y < 0) {
            dh = w->y;
            y = 0;
            if (dh < PE_LB_ROW_H + 2) {
                dh = PE_LB_ROW_H + 2;
                y = w->y - dh;
                if (y < 0) {
                    y = 0;
                }
            }
        }
    }
    *ox = x;
    *oy = y;
    *ow = w->w;
    *oh = (uint32_t)dh;
}

/* ドロップを開く。開いたら CBN_DROPDOWN を送る。 */
static void cb_drop_open(int wi) {
    pe_window *w = &g_windows[wi];
    if (!w->used || w->ctrl != PE_CTRL_COMBOBOX ||
        (w->style & 3u) == CBS_SIMPLE) {
        return;
    }
    if (g_cbdrop.open) {
        if (g_cbdrop.win == wi) {
            return;
        }
        cb_drop_close(0);
    }
    int32_t x, y;
    uint32_t gw, gh;
    cb_drop_geom(w, &x, &y, &gw, &gh);
    int32_t dh = (int32_t)gh;
    g_cbdrop.open = 1;
    g_cbdrop.win = wi;
    g_cbdrop.hot = (w->lb_sel >= 0)
                       ? w->lb_sel
                       : (w->lb_count > 0 ? 0 : -1);
    g_cbdrop.press = -1;
    g_cbdrop.x = x;
    g_cbdrop.y = y;
    g_cbdrop.w = gw;
    g_cbdrop.h = gh;
    g_cbdrop.od_mask = 0;
    g_cbdrop.od_sel_mask = 0;
    /* ドロップ DC の状態を開くたびに初期化する
     * (メニュー DC と同じ流儀、段階 16)。 */
    g_drop_dc_win.text_color = 0x000000;
    g_drop_dc_win.bk_color = 0xFFFFFF;
    g_drop_dc_win.pen = 0;
    g_drop_dc_win.brush = 0;
    g_drop_dc_win.font = 0;
    if (g_cbdrop.hot >= 0) {
        if (g_cbdrop.hot < w->lb_top) {
            w->lb_top = g_cbdrop.hot;
        }
        /* 段階 16: 強調項目が収まるまで先頭を進める
         * (項目ごとの高さで判定)。 */
        while (w->lb_top < g_cbdrop.hot &&
               lb_y_off(w, g_cbdrop.hot) +
                           lb_h_at(w, g_cbdrop.hot) >
                       dh - 2) {
            w->lb_top++;
        }
    }
    cb_drop_paint();
    cb_notify(wi, CBN_DROPDOWN);
}

/* 項目を選んで閉じる (CBN_SELCHANGE は選択時に、
 * 続けて SELENDOK と CLOSEUP)。 */
static void cb_drop_commit(int idx) {
    int wi = g_cbdrop.win;
    if (wi < 0) {
        return;
    }
    cb_set_sel(wi, idx, 1);
    cb_drop_close(1);
}

/* ドロップ中の入力。ポップアップと同じく入力を
 * 独占する (pe_gui_push_input から呼ばれる)。 */
static void cb_drop_input(const pe_input_event *ev) {
    int wi = g_cbdrop.win;
    if (wi < 0 || !g_windows[wi].used) {
        g_cbdrop.open = 0;
        g_cbdrop.win = -1;
        return;
    }
    pe_window *w = &g_windows[wi];
    if (ev->kind == PE_IN_KEY) {
        if (ev->up) {
            return;
        }
        if (ev->vk == 0x1B) { /* Esc: 変更せず閉じる */
            cb_drop_close(2);
            return;
        }
        if (ev->vk == 0x0D) { /* Enter: 強調項目を確定 */
            if (g_cbdrop.hot >= 0) {
                cb_drop_commit(g_cbdrop.hot);
            } else {
                cb_drop_close(0);
            }
            return;
        }
        if (ev->vk == 0x26 || ev->vk == 0x28) {
            int hot = g_cbdrop.hot;
            if (ev->vk == 0x26) {
                hot = (hot < 0) ? w->lb_count - 1 : hot - 1;
            } else {
                hot = (hot < 0) ? 0 : hot + 1;
            }
            if (hot >= 0 && hot < w->lb_count &&
                hot != g_cbdrop.hot) {
                int oldhot = g_cbdrop.hot;
                int oldtop = w->lb_top;
                g_cbdrop.hot = hot;
                /* 段階 16: 項目ごとの高さで先頭を
                 * 調整する。 */
                if (hot < w->lb_top) {
                    w->lb_top = hot;
                }
                while (w->lb_top < hot &&
                       lb_y_off(w, hot) +
                                   lb_h_at(w, hot) >
                               (int32_t)g_cbdrop.h - 2) {
                    w->lb_top++;
                }
                if (win_is_owner_draw(w)) {
                    /* オーナードロー (段階 16): 描画は
                     * 待ち文脈の連鎖が担うので、ここは
                     * 印だけ。先頭が動いたら見える範囲
                     * 全体に描き直しの印を立てる。 */
                    if (w->lb_top != oldtop) {
                        cb_drop_paint();
                    } else {
                        if (oldhot >= 0) {
                            g_cbdrop.od_sel_mask |=
                                (1u << oldhot);
                        }
                        g_cbdrop.od_sel_mask |=
                            (1u << hot);
                    }
                } else {
                    cb_drop_paint();
                }
            }
        }
        return; /* その他のキーは飲み込む */
    }
    if (ev->kind != PE_IN_MOUSE) {
        return;
    }
    int inside = ev->x >= g_cbdrop.x &&
                 ev->x < g_cbdrop.x + (int32_t)g_cbdrop.w &&
                 ev->y >= g_cbdrop.y &&
                 ev->y < g_cbdrop.y + (int32_t)g_cbdrop.h;
    int row = -1;
    if (inside) {
        /* 段階 16: 項目ごとの高さで当たり判定する。 */
        row = lb_idx_at_y(
            w, (int32_t)(ev->y - g_cbdrop.y - 1));
        if (row < 0 || row >= w->lb_count) {
            row = -1;
        }
    }
    int down_edge = (ev->buttons & 1) && !(g_mouse_buttons & 1);
    int up_edge = !(ev->buttons & 1) && (g_mouse_buttons & 1);
    if (row >= 0 && row != g_cbdrop.hot) {
        /* 移動でも押下中でも強調は付いてくる。 */
        int oldhot = g_cbdrop.hot;
        g_cbdrop.hot = row;
        if (win_is_owner_draw(w)) {
            /* オーナードロー (段階 16): 印だけ立てる
             * (描画は待ち文脈の連鎖)。 */
            if (oldhot >= 0) {
                g_cbdrop.od_sel_mask |= (1u << oldhot);
            }
            g_cbdrop.od_sel_mask |= (1u << row);
        } else {
            cb_drop_paint();
        }
    }
    if (down_edge) {
        if (inside) {
            g_cbdrop.press = row;
        } else {
            /* 一覧の外を押した: ボタンの再クリックは
             * 素閉じ、それ以外は取消として閉じる。 */
            int on_btn =
                ev->x >= w->x + (int32_t)w->w - PE_CB_BTN_W &&
                ev->x < w->x + (int32_t)w->w &&
                ev->y >= w->y &&
                ev->y < w->y + PE_CB_EDIT_H;
            cb_drop_close(on_btn ? 0 : 2);
        }
        return;
    }
    if (up_edge) {
        int pr = g_cbdrop.press;
        g_cbdrop.press = -1;
        if (inside && row >= 0 && (pr < 0 || pr == row)) {
            /* 押下がボタン (開く操作) から始まった場合も
             * 一覧上で離せばその項目を確定する。 */
            cb_drop_commit(row);
        }
        return;
    }
}

/* 編集部へのキー (単一行 EDIT と同じキャレット
 * モデル。変更通知は CBN_EDITCHANGE)。段階 11 で
 * Home / End と Shift 付き移動の選択拡張を EDIT と
 * 揃えた (アンカーの規則も同じ)。 */
static void cb_edit_key(int slot, const pe_input_event *ev) {
    pe_window *w = &g_windows[slot];
    edit_fix_sel(w);
    int caret = w->caret;
    int slo = w->sel_lo, shi = w->sel_hi;
    int changed = 0;
    int moved = 0;
    int sel_kept = 0;
    if (ev->vk == 0x25 || ev->vk == 0x27 ||
        ev->vk == 0x24 || ev->vk == 0x23) {
        int len = (int)strlen(w->title);
        int anchor = (shi > slo)
                         ? ((caret == shi) ? slo : shi)
                         : caret;
        int nc = caret;
        if (ev->vk == 0x25) { /* Left */
            if (!ev->shift && shi > slo) {
                nc = slo;
            } else if (caret > 0) {
                nc = caret - 1;
            }
        } else if (ev->vk == 0x27) { /* Right */
            if (!ev->shift && shi > slo) {
                nc = shi;
            } else if (caret < len) {
                nc = caret + 1;
            }
        } else if (ev->vk == 0x24) { /* Home */
            nc = 0;
        } else { /* End */
            nc = len;
        }
        if (ev->shift) {
            if (nc != caret) {
                w->caret = nc;
                w->sel_lo = (anchor < nc) ? anchor : nc;
                w->sel_hi = (anchor < nc) ? nc : anchor;
                moved = 1;
                sel_kept = 1;
            }
        } else if (nc != caret || shi > slo) {
            caret = nc;
            moved = 1;
        }
    } else if (ev->ch == 0x08) { /* Backspace */
        if (shi > slo) {
            changed = edit_mutate(w, slo, shi, "") >= 0;
        } else if (caret > 0) {
            changed = edit_mutate(w, caret - 1, caret, "") >=
                      0;
        }
        if (changed) {
            caret = w->caret;
        }
    } else if (ev->ch >= 0x20 && ev->ch != 0x7F) {
        char one[2] = {(char)ev->ch, '\0'};
        changed = edit_mutate(w, slo, shi, one) >= 0;
        if (changed) {
            caret = w->caret;
        }
    }
    if (!changed && !moved) {
        return;
    }
    if (!changed && !sel_kept) {
        w->caret = caret;
        w->sel_lo = w->sel_hi = caret;
    }
    ctrl_paint_slot(slot);
    if (changed) {
        /* 打鍵では選択は変えない (実物と同じ)。 */
        cb_notify(slot, CBN_EDITCHANGE);
    }
}

/* フォーカス中のコンボへのキー (閉じている状態)。 */
static void cb_key(int slot, const pe_input_event *ev) {
    pe_window *w = &g_windows[slot];
    uint32_t kind = w->style & 3u;
    if (ev->vk == 0x73) { /* F4: 一覧の開閉 */
        if (kind != CBS_SIMPLE) {
            if (g_cbdrop.open && g_cbdrop.win == slot) {
                cb_drop_close(0);
            } else {
                cb_drop_open(slot);
            }
        }
        return;
    }
    if (ev->vk == 0x26 || ev->vk == 0x28) {
        /* 上下: 選択を 1 つ動かして通知する。 */
        int ns;
        if (ev->vk == 0x28) {
            ns = (w->lb_sel < 0) ? 0 : w->lb_sel + 1;
        } else {
            ns = (w->lb_sel < 0) ? w->lb_count - 1
                                 : w->lb_sel - 1;
        }
        if (ns >= 0 && ns < w->lb_count) {
            cb_set_sel(slot, ns, 1);
        }
        return;
    }
    if (kind == CBS_DROPDOWNLIST) {
        return; /* 編集部が無いので文字キーは受けない */
    }
    cb_edit_key(slot, ev);
}

/* ---- 共通ファイルダイアログ (段階 5) ---- */

/* 現在の接頭辞の下の一覧を作る。VFS は '/' 区切りの
 * 名前を持つフラットな名前空間なので、接頭辞の次の
 * 階層までをフォルダとして見せる。フォルダはフィルタに
 * 関わらず並べ、ファイルはパターンで絞る。 */
static void fd_build_listing(void) {
    pe_filedlg *d = &g_filedlg;
    d->n_entries = 0;
    d->sel = -1;
    d->top = 0;
    /* 一覧を作り直したら複数選択の印は落とす
     * (段階 11: 階層を移動したら選択は解ける)。 */
    memset(d->marked, 0, sizeof(d->marked));
    size_t dl = strlen(d->dir);
    if (dl > 0 && d->n_entries < PE_FD_MAX_ENTRIES) {
        pe_fd_entry *en = &d->entries[d->n_entries++];
        en->is_dir = 1;
        memcpy(en->name, "..", 3);
    }
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0;; i++) {
            const char *name = vfs_file_name(i);
            if (name == NULL) {
                break;
            }
            if (dl > 0 && strncmp(name, d->dir, dl) != 0) {
                continue;
            }
            const char *rest = name + dl;
            if (rest[0] == '\0') {
                continue;
            }
            const char *slash = strchr(rest, '/');
            if (pass == 0) {
                if (slash == NULL) {
                    continue;
                }
                size_t cl = (size_t)(slash - rest);
                if (cl == 0 || cl >= sizeof(d->entries[0].name)) {
                    continue;
                }
                int dup = 0;
                for (int k = 0; k < d->n_entries; k++) {
                    if (d->entries[k].is_dir &&
                        strlen(d->entries[k].name) == cl &&
                        strncmp(d->entries[k].name, rest,
                                cl) == 0) {
                        dup = 1;
                        break;
                    }
                }
                if (dup || d->n_entries >= PE_FD_MAX_ENTRIES) {
                    continue;
                }
                pe_fd_entry *en = &d->entries[d->n_entries++];
                en->is_dir = 1;
                memcpy(en->name, rest, cl);
                en->name[cl] = '\0';
            } else {
                if (slash != NULL) {
                    continue;
                }
                if (!find_pattern_match(d->pattern, rest)) {
                    continue;
                }
                if (d->n_entries >= PE_FD_MAX_ENTRIES) {
                    continue;
                }
                pe_fd_entry *en = &d->entries[d->n_entries++];
                en->is_dir = 0;
                size_t nl = strlen(rest);
                if (nl >= sizeof(en->name)) {
                    nl = sizeof(en->name) - 1;
                }
                memcpy(en->name, rest, nl);
                en->name[nl] = '\0';
            }
        }
    }
}

static void fd_paint(void) {
    pe_filedlg *d = &g_filedlg;
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    int32_t x = d->x, y = d->y;
    e->fb_fill((uint32_t)x, (uint32_t)y, PE_FD_W, PE_FD_H,
               0xF0F0F0);
    e->fb_fill((uint32_t)x, (uint32_t)y, PE_FD_W, 1, 0x808080);
    e->fb_fill((uint32_t)x, (uint32_t)(y + PE_FD_H - 1), PE_FD_W,
               1, 0x808080);
    e->fb_fill((uint32_t)x, (uint32_t)y, 1, PE_FD_H, 0x808080);
    e->fb_fill((uint32_t)(x + PE_FD_W - 1), (uint32_t)y, 1,
               PE_FD_H, 0x808080);
    e->fb_fill((uint32_t)x, (uint32_t)y, PE_FD_W, 36, 0x2456A6);
    if (e->fb_text != NULL) {
        e->fb_text((uint32_t)(x + 8), (uint32_t)(y + 2),
                   d->title, 0xFFFFFF);
        char line[160];
        const char *shown = (d->dir[0] != '\0') ? d->dir : "/";
        size_t n = 0;
        const char *pre = "Dir: ";
        while (pre[n] != '\0' && n < sizeof(line) - 1) {
            line[n] = pre[n];
            n++;
        }
        size_t sn = strlen(shown);
        if (n + sn > sizeof(line) - 1) {
            sn = sizeof(line) - 1 - n;
        }
        memcpy(line + n, shown, sn);
        line[n + sn] = '\0';
        e->fb_text((uint32_t)(x + 12), (uint32_t)(y + 44), line,
                   0xFFFFFF);
    }
    int32_t lx = x + 12, ly = y + 64;
    uint32_t lw = PE_FD_W - 24;
    e->fb_fill((uint32_t)lx, (uint32_t)ly, lw,
               PE_FD_ROWS * PE_LB_ROW_H, 0xFFFFFF);
    e->fb_fill((uint32_t)lx, (uint32_t)ly, lw, 1, 0x808080);
    e->fb_fill((uint32_t)lx,
               (uint32_t)(ly + PE_FD_ROWS * PE_LB_ROW_H - 1), lw,
               1, 0x808080);
    e->fb_fill((uint32_t)lx, (uint32_t)ly, 1,
               PE_FD_ROWS * PE_LB_ROW_H, 0x808080);
    e->fb_fill((uint32_t)(lx + (int32_t)lw - 1), (uint32_t)ly, 1,
               PE_FD_ROWS * PE_LB_ROW_H, 0x808080);
    for (int r = 0; r < PE_FD_ROWS; r++) {
        int idx = d->top + r;
        if (idx >= d->n_entries) {
            break;
        }
        pe_fd_entry *en = &d->entries[idx];
        int32_t y0 = ly + r * PE_LB_ROW_H;
        if (idx == d->sel) {
            e->fb_fill((uint32_t)(lx + 1), (uint32_t)(y0 + 1),
                       lw - 2, PE_LB_ROW_H - 1, 0x2456A6);
        } else if (d->multi && d->marked[idx]) {
            /* 複数選択の印が付いた行 (段階 11)。 */
            e->fb_fill((uint32_t)(lx + 1), (uint32_t)(y0 + 1),
                       lw - 2, PE_LB_ROW_H - 1, 0x3A6EA5);
        }
        if (e->fb_text != NULL) {
            char disp[72];
            size_t nl = 0;
            if (d->multi && d->marked[idx] && !en->is_dir) {
                disp[nl++] = '*';
                disp[nl++] = ' ';
            }
            size_t el = strlen(en->name);
            if (nl + el > sizeof(disp) - 2) {
                el = sizeof(disp) - 2 - nl;
            }
            memcpy(disp + nl, en->name, el);
            nl += el;
            if (en->is_dir && strcmp(en->name, "..") != 0) {
                disp[nl++] = '/';
            }
            disp[nl] = '\0';
            e->fb_text((uint32_t)(lx + 4), (uint32_t)(y0 + 1),
                       disp, 0xFFFFFF);
        }
    }
    /* 名前欄。 */
    int32_t nx = x + 12, ny = y + PE_FD_H - 64;
    e->fb_fill((uint32_t)nx, (uint32_t)ny, PE_FD_W - 24, 24,
               0xFFFFFF);
    e->fb_fill((uint32_t)nx, (uint32_t)ny, PE_FD_W - 24, 1,
               0x808080);
    e->fb_fill((uint32_t)nx, (uint32_t)(ny + 23), PE_FD_W - 24, 1,
               0x808080);
    e->fb_fill((uint32_t)nx, (uint32_t)ny, 1, 24, 0x808080);
    e->fb_fill((uint32_t)(nx + PE_FD_W - 25), (uint32_t)ny, 1, 24,
               0x808080);
    if (e->fb_text != NULL && d->name[0] != '\0') {
        e->fb_text((uint32_t)(nx + 4), (uint32_t)(ny + 2),
                   d->name, 0xFFFFFF);
    }
    size_t nn = strlen(d->name);
    int32_t cx = nx + 5 + (int32_t)nn * 16;
    if (cx + 2 < nx + PE_FD_W - 26) {
        e->fb_fill((uint32_t)cx, (uint32_t)(ny + 3), 2, 18,
                   0x000000);
    }
    /* ボタン (MessageBox と同じ寸法と並び)。 */
    const char *ok_label = d->save ? "Save" : "Open";
    int32_t ok_x = x + PE_FD_W - 196;
    int32_t cancel_x = x + PE_FD_W - 100;
    int32_t btn_y = y + PE_FD_H - 32;
    const char *labels[2] = {ok_label, "Cancel"};
    int32_t bx[2] = {ok_x, cancel_x};
    for (int i = 0; i < 2; i++) {
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, PE_MB_BTN_W,
                   PE_MB_BTN_H, 0xE1E1E1);
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, PE_MB_BTN_W,
                   1, 0x808080);
        e->fb_fill((uint32_t)bx[i],
                   (uint32_t)(btn_y + PE_MB_BTN_H - 1),
                   PE_MB_BTN_W, 1, 0x808080);
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, 1,
                   PE_MB_BTN_H, 0x808080);
        e->fb_fill((uint32_t)(bx[i] + PE_MB_BTN_W - 1),
                   (uint32_t)btn_y, 1, PE_MB_BTN_H, 0x808080);
        if (e->fb_text != NULL) {
            size_t n2 = strlen(labels[i]);
            int32_t tx = bx[i] +
                         (PE_MB_BTN_W - (int32_t)n2 * 16) / 2;
            e->fb_text((uint32_t)tx, (uint32_t)(btn_y + 2),
                       labels[i], 0xFFFFFF);
        }
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* 箱を消して下の窓を描き直させる (MessageBox と同じ)。 */
static void fd_dismiss(int result) {
    pe_filedlg *d = &g_filedlg;
    d->result = result;
    d->done = 1;
    const compat_ext_io *e = gui_ext();
    if (e != NULL && e->fb_fill != NULL) {
        e->fb_fill((uint32_t)d->x, (uint32_t)d->y, PE_FD_W,
                   PE_FD_H, 0x000000);
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].ctrl == PE_CTRL_NONE) {
            g_windows[i].dirty = 1;
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        ctrl_paint_slot(i);
        menu_repaint_window(i);
    }
    if (e != NULL && e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* ---- 上書き確認の小箱 (段階 11) ----
 * OFN_OVERWRITEPROMPT の確認は MessageBox と同じ
 * 見た目の小箱をファイルダイアログの内側に重ねて
 * 出す。ファイルダイアログのモーダル待ちの中で完結
 * させるため、MessageBox の yield は使わず、状態は
 * pe_filedlg.prompt で持ち、入力は fd_input が振り
 * 分ける。Yes で確定 (fd_dismiss(1))、No / Esc で
 * 小箱だけ閉じてダイアログへ戻る。 */
#define PE_FD_PROMPT_W 340
#define PE_FD_PROMPT_H 150

static void fd_prompt_rect(int32_t *px, int32_t *py) {
    pe_filedlg *d = &g_filedlg;
    *px = d->x + (PE_FD_W - PE_FD_PROMPT_W) / 2;
    *py = d->y + (PE_FD_H - PE_FD_PROMPT_H) / 2;
}

static void fd_prompt_btn_rects(int32_t px, int32_t py,
                                int32_t *yes_x, int32_t *no_x,
                                int32_t *btn_y) {
    *btn_y = py + PE_FD_PROMPT_H - PE_MB_BTN_H - 12;
    *yes_x = px + PE_FD_PROMPT_W / 2 - PE_MB_BTN_W - 8;
    *no_x = px + PE_FD_PROMPT_W / 2 + 8;
}

static void fd_prompt_paint(void) {
    pe_filedlg *d = &g_filedlg;
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_fill == NULL) {
        return;
    }
    int32_t px, py;
    fd_prompt_rect(&px, &py);
    e->fb_fill((uint32_t)px, (uint32_t)py, PE_FD_PROMPT_W,
               PE_FD_PROMPT_H, 0xF0F0F0);
    e->fb_fill((uint32_t)px, (uint32_t)py, PE_FD_PROMPT_W, 1,
               0x808080);
    e->fb_fill((uint32_t)px,
               (uint32_t)(py + PE_FD_PROMPT_H - 1),
               PE_FD_PROMPT_W, 1, 0x808080);
    e->fb_fill((uint32_t)px, (uint32_t)py, 1, PE_FD_PROMPT_H,
               0x808080);
    e->fb_fill((uint32_t)(px + PE_FD_PROMPT_W - 1),
               (uint32_t)py, 1, PE_FD_PROMPT_H, 0x808080);
    e->fb_fill((uint32_t)px, (uint32_t)py, PE_FD_PROMPT_W, 36,
               0x2456A6);
    if (e->fb_text != NULL) {
        e->fb_text((uint32_t)(px + 8), (uint32_t)(py + 2),
                   d->title, 0xFFFFFF);
        /* "\"<ファイル名>\" already exists." */
        const char *base = strrchr(d->chosen, '/');
        base = (base != NULL) ? base + 1 : d->chosen;
        char line[64];
        size_t n = 0;
        line[n++] = '"';
        size_t bl = strlen(base);
        if (bl > 24) {
            bl = 24;
        }
        memcpy(line + n, base, bl);
        n += bl;
        const char *suf = "\" already exists.";
        size_t sl = strlen(suf);
        if (n + sl >= sizeof(line)) {
            sl = sizeof(line) - 1 - n;
        }
        memcpy(line + n, suf, sl);
        line[n + sl] = '\0';
        e->fb_text((uint32_t)(px + 16), (uint32_t)(py + 48),
                   line, 0xFFFFFF);
        e->fb_text((uint32_t)(px + 16), (uint32_t)(py + 72),
                   "Replace it?", 0xFFFFFF);
    }
    int32_t yes_x, no_x, btn_y;
    fd_prompt_btn_rects(px, py, &yes_x, &no_x, &btn_y);
    const char *labels[2] = {"Yes", "No"};
    int32_t bx[2] = {yes_x, no_x};
    for (int i = 0; i < 2; i++) {
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y,
                   PE_MB_BTN_W, PE_MB_BTN_H, 0xE1E1E1);
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y,
                   PE_MB_BTN_W, 1, 0x808080);
        e->fb_fill((uint32_t)bx[i],
                   (uint32_t)(btn_y + PE_MB_BTN_H - 1),
                   PE_MB_BTN_W, 1, 0x808080);
        e->fb_fill((uint32_t)bx[i], (uint32_t)btn_y, 1,
                   PE_MB_BTN_H, 0x808080);
        e->fb_fill((uint32_t)(bx[i] + PE_MB_BTN_W - 1),
                   (uint32_t)btn_y, 1, PE_MB_BTN_H, 0x808080);
        if (e->fb_text != NULL) {
            size_t ll = strlen(labels[i]);
            int32_t tx = bx[i] +
                         (PE_MB_BTN_W - (int32_t)ll * 16) / 2;
            e->fb_text((uint32_t)tx, (uint32_t)(btn_y + 2),
                       labels[i], 0xFFFFFF);
        }
    }
    if (e->fb_flush != NULL) {
        e->fb_flush();
    }
}

static void fd_prompt_input(const pe_input_event *ev) {
    pe_filedlg *d = &g_filedlg;
    if (ev->kind == PE_IN_KEY) {
        if (ev->up) {
            return;
        }
        if (ev->vk == 0x1B || ev->ch == 'n' ||
            ev->ch == 'N') {
            d->prompt = 0;
            fd_paint();
            return;
        }
        if (ev->vk == 0x0D || ev->ch == 'y' ||
            ev->ch == 'Y') {
            d->prompt = 0;
            fd_dismiss(1);
            return;
        }
        return;
    }
    if (ev->kind != PE_IN_MOUSE) {
        return;
    }
    g_mouse_x = ev->x;
    g_mouse_y = ev->y;
    uint32_t prev = g_mouse_buttons;
    int down_edge = (ev->buttons & 1) && !(prev & 1);
    g_mouse_buttons = ev->buttons;
    if (!down_edge) {
        return;
    }
    int32_t px, py, yes_x, no_x, btn_y;
    fd_prompt_rect(&px, &py);
    fd_prompt_btn_rects(px, py, &yes_x, &no_x, &btn_y);
    if (ev->y >= btn_y && ev->y < btn_y + PE_MB_BTN_H) {
        if (ev->x >= yes_x && ev->x < yes_x + PE_MB_BTN_W) {
            d->prompt = 0;
            fd_dismiss(1);
            return;
        }
        if (ev->x >= no_x && ev->x < no_x + PE_MB_BTN_W) {
            d->prompt = 0;
            fd_paint();
            return;
        }
    }
}

/* パスのディレクトリ部分が実在するか (段階 11 の
 * OFN_PATHMUSTEXIST)。この VFS で「フォルダ」は
 * 名前の接頭辞なので、接頭辞を持つファイルが
 * 1 つでもあれば実在とする。'/' を含まないパスは
 * 現在のフォルダ (実在) を指す。 */
static int fd_path_dir_exists(const char *path) {
    const char *slash = strrchr(path, '/');
    if (slash == NULL) {
        return 1;
    }
    size_t dl = (size_t)(slash - path) + 1;
    for (int i = 0;; i++) {
        const char *n = vfs_file_name(i);
        if (n == NULL) {
            return 0;
        }
        if (strncmp(n, path, dl) == 0) {
            return 1;
        }
    }
}

/* 複数選択の確定 (段階 11): 実物の複数選択形式
 * 「ディレクトリ NUL 名前 NUL ... NUL NUL」を
 * chosen_multi へ組む。ゲストのバッファ
 * (nMaxFile) に入り切らなければ、部分書き込みを
 * せず FNERR_BUFFERTOOSMALL を立てて失敗にする。 */
static void fd_ok_multi(void) {
    pe_filedlg *d = &g_filedlg;
    size_t dl = strlen(d->dir);
    size_t dirlen = (dl > 0) ? dl - 1 : 0;
    size_t total = dirlen + 1 + 1; /* dir + NUL + 終端 NUL */
    for (int i = 0; i < d->n_entries; i++) {
        if (d->marked[i] && !d->entries[i].is_dir) {
            total += strlen(d->entries[i].name) + 1;
        }
    }
    if (total > sizeof(d->chosen_multi) ||
        total > d->file_cap) {
        g_cdlg_err = FNERR_BUFFERTOOSMALL;
        fd_dismiss(0);
        return;
    }
    size_t o = 0;
    memcpy(d->chosen_multi, d->dir, dirlen);
    o = dirlen;
    d->chosen_multi[o++] = '\0';
    for (int i = 0; i < d->n_entries; i++) {
        if (d->marked[i] && !d->entries[i].is_dir) {
            size_t nl = strlen(d->entries[i].name);
            memcpy(d->chosen_multi + o, d->entries[i].name,
                   nl);
            o += nl;
            d->chosen_multi[o++] = '\0';
        }
    }
    d->chosen_multi[o++] = '\0';
    d->chosen_len = (uint32_t)o;
    fd_dismiss(1);
}

static void fd_ok(void) {
    pe_filedlg *d = &g_filedlg;
    /* 複数選択 (段階 11): 印が 2 つ以上なら複数形式で
     * 確定し、1 つならその項目のフルパスで通常の
     * 単一形式にする。名前欄の入力より印を優先する。 */
    if (d->multi) {
        int cnt = 0, first = -1;
        for (int i = 0; i < d->n_entries; i++) {
            if (d->marked[i] && !d->entries[i].is_dir) {
                if (first < 0) {
                    first = i;
                }
                cnt++;
            }
        }
        if (cnt >= 2) {
            fd_ok_multi();
            return;
        }
        if (cnt == 1) {
            char path[192];
            size_t dl = strlen(d->dir);
            size_t nl = strlen(d->entries[first].name);
            if (dl + nl >= sizeof(path)) {
                return;
            }
            memcpy(path, d->dir, dl);
            memcpy(path + dl, d->entries[first].name, nl + 1);
            if ((d->flags & OFN_FILEMUSTEXIST) &&
                !vfs_exists(path)) {
                return;
            }
            memcpy(d->chosen, path, dl + nl + 1);
            fd_dismiss(1);
            return;
        }
    }
    char name[128];
    name[0] = '\0';
    if (d->name[0] != '\0') {
        size_t nl = strlen(d->name);
        memcpy(name, d->name, nl + 1);
    } else if (d->sel >= 0 && d->sel < d->n_entries &&
               !d->entries[d->sel].is_dir) {
        size_t nl = strlen(d->entries[d->sel].name);
        memcpy(name, d->entries[d->sel].name, nl + 1);
    }
    if (name[0] == '\0') {
        return; /* 決める材料が無い: 箱は開いたまま */
    }
    char path[192];
    size_t pl = 0;
    if (strchr(name, '/') != NULL) {
        /* 名前欄にパスが打たれたらそれ自体をパスにする。 */
        pl = strlen(name);
        if (pl >= sizeof(path)) {
            return;
        }
        memcpy(path, name, pl + 1);
    } else {
        size_t dl = strlen(d->dir);
        size_t nl = strlen(name);
        if (dl + nl >= sizeof(path)) {
            return;
        }
        memcpy(path, d->dir, dl);
        memcpy(path + dl, name, nl + 1);
        pl = dl + nl;
    }
    if (!d->save) {
        /* 開く側の実在チェックはフラグで決める
         * (段階 11: 段階 5 では無条件に必須だった)。
         * OFN_FILEMUSTEXIST が無ければ、実在しない
         * 名前でも確定できる (実物と同じ)。 */
        if ((d->flags & OFN_FILEMUSTEXIST) &&
            !vfs_exists(path)) {
            return;
        }
        if ((d->flags & OFN_PATHMUSTEXIST) &&
            !fd_path_dir_exists(path)) {
            return;
        }
    } else if (d->defext[0] != '\0') {
        /* 保存側: 拡張子が無ければ lpstrDefExt を足す。 */
        const char *base = strrchr(path, '/');
        base = (base != NULL) ? base + 1 : path;
        if (strchr(base, '.') == NULL) {
            size_t el = strlen(d->defext);
            if (pl + 1 + el < sizeof(path)) {
                path[pl++] = '.';
                memcpy(path + pl, d->defext, el + 1);
            }
        }
    }
    size_t cl = strlen(path);
    memcpy(d->chosen, path, cl + 1);
    if (d->save && (d->flags & OFN_OVERWRITEPROMPT) &&
        vfs_exists(path)) {
        /* 上書き確認 (段階 11): 小箱を出し、確定は
         * Yes のときだけ。No では箱へ戻る。 */
        d->prompt = 1;
        fd_prompt_paint();
        return;
    }
    fd_dismiss(1);
}

static void fd_navigate(int idx) {
    pe_filedlg *d = &g_filedlg;
    pe_fd_entry *en = &d->entries[idx];
    if (strcmp(en->name, "..") == 0) {
        /* 接頭辞の最後の階層を外す。 */
        size_t dl = strlen(d->dir);
        if (dl > 0) {
            d->dir[dl - 1] = '\0'; /* 末尾の '/' を落とす */
            char *s = strrchr(d->dir, '/');
            if (s != NULL) {
                s[1] = '\0';
            } else {
                d->dir[0] = '\0';
            }
        }
    } else {
        size_t dl = strlen(d->dir);
        size_t nl = strlen(en->name);
        if (dl + nl + 2 <= sizeof(d->dir)) {
            memcpy(d->dir + dl, en->name, nl);
            d->dir[dl + nl] = '/';
            d->dir[dl + nl + 1] = '\0';
        }
    }
    d->name[0] = '\0';
    fd_build_listing();
    fd_paint();
}

static void fd_input(const pe_input_event *ev) {
    pe_filedlg *d = &g_filedlg;
    if (d->prompt) {
        /* 上書き確認の小箱が出ている間はそちらが
         * 入力を独占する (段階 11)。 */
        fd_prompt_input(ev);
        return;
    }
    if (ev->kind == PE_IN_KEY) {
        if (ev->up) {
            return; /* 解放は無視 (段階 6) */
        }
        if (ev->vk == 0x1B) { /* Escape */
            fd_dismiss(0);
            return;
        }
        if (ev->vk == 0x0D) { /* Enter */
            fd_ok();
            return;
        }
        if (ev->vk == 0x26 || ev->vk == 0x28) { /* Up / Down */
            if (d->n_entries <= 0) {
                return;
            }
            int sel = d->sel + ((ev->vk == 0x28) ? 1 : -1);
            if (sel < 0) {
                sel = 0;
            }
            if (sel >= d->n_entries) {
                sel = d->n_entries - 1;
            }
            d->sel = sel;
            if (sel < d->top) {
                d->top = sel;
            }
            if (sel >= d->top + PE_FD_ROWS) {
                d->top = sel - PE_FD_ROWS + 1;
            }
            if (!d->entries[sel].is_dir) {
                size_t nl = strlen(d->entries[sel].name);
                memcpy(d->name, d->entries[sel].name, nl + 1);
            }
            fd_paint();
            return;
        }
        if (ev->ch == 0x08) { /* Backspace */
            size_t n = strlen(d->name);
            if (n > 0) {
                d->name[n - 1] = '\0';
                fd_paint();
            }
            return;
        }
        if (d->multi && ev->ch == ' ' && d->sel >= 0 &&
            d->sel < d->n_entries &&
            !d->entries[d->sel].is_dir) {
            /* 複数選択: Space で選択中の項目の印を
             * 付け外しする (段階 11)。 */
            d->marked[d->sel] = (uint8_t)!d->marked[d->sel];
            fd_paint();
            return;
        }
        if (ev->ch >= 0x20 && ev->ch < 0x7F) {
            size_t n = strlen(d->name);
            if (n + 1 < sizeof(d->name)) {
                d->name[n] = (char)ev->ch;
                d->name[n + 1] = '\0';
                fd_paint();
            }
        }
        return;
    }
    if (ev->kind != PE_IN_MOUSE) {
        return;
    }
    g_mouse_x = ev->x;
    g_mouse_y = ev->y;
    uint32_t prev = g_mouse_buttons;
    int down_edge = (ev->buttons & 1) && !(prev & 1);
    g_mouse_buttons = ev->buttons;
    if (!down_edge) {
        return;
    }
    int32_t ok_x = d->x + PE_FD_W - 196;
    int32_t cancel_x = d->x + PE_FD_W - 100;
    int32_t btn_y = d->y + PE_FD_H - 32;
    if (ev->y >= btn_y && ev->y < btn_y + PE_MB_BTN_H) {
        if (ev->x >= ok_x && ev->x < ok_x + PE_MB_BTN_W) {
            fd_ok();
            return;
        }
        if (ev->x >= cancel_x && ev->x < cancel_x + PE_MB_BTN_W) {
            fd_dismiss(0);
            return;
        }
    }
    int32_t lx = d->x + 12, ly = d->y + 64;
    if (ev->x >= lx && ev->x < lx + (PE_FD_W - 24) &&
        ev->y >= ly && ev->y < ly + PE_FD_ROWS * PE_LB_ROW_H) {
        int row = (int)(ev->y - ly) / PE_LB_ROW_H;
        int idx = d->top + row;
        if (idx >= 0 && idx < d->n_entries) {
            if (d->entries[idx].is_dir) {
                fd_navigate(idx);
            } else {
                d->sel = idx;
                if (d->multi) {
                    /* 複数選択: クリックで印を付け外し
                     * する (段階 11)。 */
                    d->marked[idx] =
                        (uint8_t)!d->marked[idx];
                }
                size_t nl = strlen(d->entries[idx].name);
                memcpy(d->name, d->entries[idx].name, nl + 1);
                fd_paint();
            }
        }
    }
}

/* ランナー用: ダイアログが終わっていれば、書き込み先と
 * パス (NUL 込み長) と OPENFILENAME へ戻すオフセット
 * (下位 16 ビット = nFileOffset、上位 = nFileExtension)
 * と結果を返す。バッファに収まらないパスは失敗にする。 */
int pe_gui_filedlg_take(uint64_t *file_ptr, char *buf,
                        uint32_t buf_cap, uint32_t *out_len,
                        uint64_t *ofn_ptr, uint32_t *off_ext,
                        uint64_t *result) {
    pe_filedlg *d = &g_filedlg;
    if (!d->active || !d->done) {
        return 0;
    }
    *result = (uint64_t)d->result;
    *file_ptr = d->file_ptr;
    *ofn_ptr = d->ofn_ptr;
    *out_len = 0;
    *off_ext = 0;
    if (d->result == 1) {
        if (d->chosen_len > 0) {
            /* 複数選択の結果 (段階 11): そのまま写す。
             * nFileOffset は最初の名前の位置、
             * nFileExtension は 0 (実物の複数形式と
             * 同じ)。入り切らなければ部分書き込みを
             * せず失敗 + FNERR_BUFFERTOOSMALL。 */
            if (d->chosen_len > d->file_cap ||
                d->chosen_len > buf_cap) {
                *result = 0;
                g_cdlg_err = FNERR_BUFFERTOOSMALL;
            } else {
                memcpy(buf, d->chosen_multi, d->chosen_len);
                *out_len = d->chosen_len;
                *off_ext =
                    (uint32_t)(strlen(d->chosen_multi) + 1);
            }
        } else {
            size_t cl = strlen(d->chosen);
            if (cl + 1 > d->file_cap || cl + 1 > buf_cap) {
                *result = 0; /* 入り切らない: 失敗として返す */
            } else {
                memcpy(buf, d->chosen, cl + 1);
                *out_len = (uint32_t)(cl + 1);
                const char *slash = strrchr(d->chosen, '/');
                uint32_t off = (slash != NULL)
                                   ? (uint32_t)(slash - d->chosen) + 1
                                   : 0;
                const char *base = (slash != NULL) ? slash + 1
                                                   : d->chosen;
                const char *dot = strrchr(base, '.');
                uint32_t ext = (dot != NULL)
                                   ? (uint32_t)(dot - d->chosen) + 1
                                   : 0;
                *off_ext = off | (ext << 16);
            }
        }
    }
    g_final_result = *result;
    d->active = 0;
    d->done = 0;
    d->chosen_len = 0;
    return 1;
}

/* ---- Tab 移動とダイアログの既定ボタン (段階 10) ----
 *
 * Tab / Shift+Tab は、フォーカスのある窓の属する
 * トップレベル窓 (ダイアログ含む) の中で、WS_TABSTOP
 * を持ち見えて有効なコントロールを、作成連番
 * (≒ テンプレート順) に辿る。候補が無ければキーは
 * 従来の経路へ落ちる。STATIC はタブストップに
 * ならない。Enter / Esc のダイアログ規則は
 * pe_gui_push_input 側に置く。 */

/* 窓の属するトップレベル祖先 (自身がトップレベル
 * なら自身)。 */
static int nav_root(int slot) {
    int s = slot;
    int guard = 0;
    while (s >= 0 && g_windows[s].used &&
           g_windows[s].parent >= 0 && guard++ < PE_MAX_WINDOWS) {
        s = g_windows[s].parent;
    }
    return s;
}

static int nav_is_stop(int slot) {
    pe_window *w = &g_windows[slot];
    if (!w->used || w->ctrl == PE_CTRL_NONE ||
        w->ctrl == PE_CTRL_STATIC) {
        return 0;
    }
    if ((w->style & WS_TABSTOP) == 0) {
        return 0;
    }
    return win_chain_visible(slot) && win_chain_enabled(slot);
}

/* cur から dir 方向の次のタブストップを返す。
 * 端では巻き戻る。候補が無ければ -1。 */
static int nav_move(int cur, int dir) {
    int root = nav_root(cur);
    if (root < 0) {
        return -1;
    }
    uint32_t cur_seq = (cur >= 0 && g_windows[cur].used)
                           ? g_windows[cur].seq
                           : 0;
    int best = -1, wrap = -1;
    uint32_t best_seq = 0, wrap_seq = 0;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (i == root || !nav_is_stop(i) ||
            !win_in_subtree(i, root)) {
            continue;
        }
        uint32_t sq = g_windows[i].seq;
        if (wrap < 0 || (dir > 0 && sq < wrap_seq) ||
            (dir < 0 && sq > wrap_seq)) {
            wrap = i;
            wrap_seq = sq;
        }
        if (dir > 0 && sq > cur_seq &&
            (best < 0 || sq < best_seq)) {
            best = i;
            best_seq = sq;
        }
        if (dir < 0 && sq < cur_seq &&
            (best < 0 || sq > best_seq)) {
            best = i;
            best_seq = sq;
        }
    }
    return (best >= 0) ? best : wrap;
}

/* Enter の既定ボタン動作: DM_SETDEFID の ID が
 * あればそれを、無ければ最初の BS_DEFPUSHBUTTON
 * の子ボタンをクリックしたことにする。どちらも
 * 無ければ IDOK の WM_COMMAND を送る (実物の
 * ダイアログの作法)。 */
static void dlg_activate_default(int dlg_slot) {
    int di = dlg_by_win(dlg_slot);
    if (di >= 0 && g_dlgs[di].defid_set) {
        int id = g_dlgs[di].defid;
        for (int i = 0; i < PE_MAX_WINDOWS; i++) {
            pe_window *w = &g_windows[i];
            if (w->used && w->parent == dlg_slot &&
                w->ctrl == PE_CTRL_BUTTON &&
                (int32_t)(uint32_t)w->ctrl_id == id) {
                button_click(i);
                return;
            }
        }
        queue_push(win_hwnd(dlg_slot), WM_COMMAND,
                   (uint64_t)(uint32_t)id, 0, 0);
        return;
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (w->used && w->parent == dlg_slot &&
            w->ctrl == PE_CTRL_BUTTON &&
            (w->style & 0xFu) == BS_DEFPUSHBUTTON) {
            button_click(i);
            return;
        }
    }
    queue_push(win_hwnd(dlg_slot), WM_COMMAND, IDOK, 0, 0);
}

void pe_gui_push_input(const pe_input_event *ev) {
    if (ev == NULL) {
        return;
    }
    /* モーダル中の MessageBox が入力を独占する。 */
    if (g_msgbox.active && !g_msgbox.done) {
        msgbox_input(ev);
        if (ev->kind == PE_IN_MOUSE) {
            g_mouse_x = ev->x;
            g_mouse_y = ev->y;
            g_mouse_buttons = ev->buttons;
        }
        return;
    }
    /* モーダル中のファイルダイアログが入力を独占する。 */
    if (g_filedlg.active && !g_filedlg.done) {
        fd_input(ev);
        return;
    }
    /* 開いているポップアップメニューが入力を独占する。 */
    if (g_popup.open) {
        popup_input(ev);
        return;
    }
    /* 開いているコンボのドロップ一覧が入力を独占する
     * (段階 10)。モーダルダイアログの中のコンボでも
     * 動くよう、ダイアログの振り分けより前に置く。 */
    if (g_cbdrop.open) {
        cb_drop_input(ev);
        if (ev->kind == PE_IN_MOUSE) {
            g_mouse_x = ev->x;
            g_mouse_y = ev->y;
            g_mouse_buttons = ev->buttons;
        }
        return;
    }
    /* モーダルダイアログ (段階 9): 入力は最も内側の
     * モーダルダイアログの系統だけに届ける。 */
    int md_win = -1;
    if (g_dlg_mlen > 0) {
        int mdi = g_dlg_mstack[g_dlg_mlen - 1];
        if (g_dlgs[mdi].used) {
            md_win = g_dlgs[mdi].win;
        }
    }
    if (ev->kind == PE_IN_KEY) {
        if (md_win >= 0) {
            /* フォーカスがダイアログの外にあったら、
             * ダイアログの中へ寄せる。 */
            int f = (g_focus_win >= 0 &&
                     g_windows[g_focus_win].used)
                        ? g_focus_win
                        : g_active_win;
            if (f < 0 || !win_in_subtree(f, md_win)) {
                gui_set_focus(dlg_first_focus(md_win));
            }
        }
        /* Alt+文字キー (段階 13): メニューバーの
         * ニーモニック。WM_SYSKEYDOWN は無いので
         * ゲストへは届けず、ホストが消費する。
         * モーダルダイアログの最中は開かない。 */
        if (ev->alt) {
            if (!ev->up && md_win < 0) {
                menu_alt_key(ev);
            }
            return;
        }
        if (ev->up) {
            /* 解放 (段階 6): アプリ窓へ WM_KEYUP を届ける。
             * lParam はリピート数 1、直前状態ビットと
             * 遷移ビットを立てる (スキャンコードはこの層
             * では追わないので 0)。ホスト実装コントロール
             * 宛の解放はホストが消費し、通知は無い。
             * WM_CHAR は作らない (TranslateMessage は
             * WM_KEYDOWN のときだけ動く)。 */
            int f = (g_focus_win >= 0 &&
                     g_windows[g_focus_win].used)
                        ? g_focus_win
                        : g_active_win;
            if (f >= 0 && g_windows[f].used &&
                g_windows[f].ctrl == PE_CTRL_NONE &&
                win_chain_enabled(f)) {
                queue_push(win_hwnd(f), WM_KEYUP, ev->vk,
                           0xC0000001u, 0);
            }
            return;
        }
        int f = (g_focus_win >= 0 && g_windows[g_focus_win].used)
                    ? g_focus_win
                    : g_active_win;
        if (f < 0 || !g_windows[f].used) {
            return;
        }
        /* 無効な窓へのキーは届けない (段階 8)。 */
        if (!win_chain_enabled(f)) {
            return;
        }
        /* ダイアログの Esc / Enter (段階 10): フォーカス
         * の属するトップレベル窓がダイアログのときだけ
         * 効く。Esc は IDCANCEL の WM_COMMAND、Enter は
         * 既定ボタンの動作 (ただしボタンにフォーカスが
         * あるときは通常のクリック処理、複数行 EDIT の
         * ES_WANTRETURN では改行が優先)。 */
        int root10 = nav_root(f);
        if (root10 >= 0 && g_windows[root10].is_dlg) {
            if (ev->vk == 0x1B) {
                queue_push(win_hwnd(root10), WM_COMMAND,
                           IDCANCEL, 0, 0);
                return;
            }
            if (ev->vk == 0x0D) {
                pe_window *fw = &g_windows[f];
                int want_ret = fw->ctrl == PE_CTRL_EDIT &&
                               edit_is_multiline(fw) &&
                               (fw->style & ES_WANTRETURN) != 0;
                if (fw->ctrl != PE_CTRL_BUTTON && !want_ret) {
                    dlg_activate_default(root10);
                    return;
                }
            }
        }
        /* Tab / Shift+Tab (段階 10): タブストップ間を
         * 作成順に辿る。候補が無ければ従来の経路へ。 */
        if (ev->vk == 0x09) {
            int nx = nav_move(f, ev->shift ? -1 : 1);
            if (nx >= 0) {
                gui_set_focus(nx);
                return;
            }
        }
        pe_window *w = &g_windows[f];
        if (w->ctrl == PE_CTRL_EDIT) {
            edit_key(f, ev);
            return;
        }
        if (w->ctrl == PE_CTRL_BUTTON) {
            if (ev->vk == 0x20 || ev->vk == 0x0D) {
                button_click(f);
            }
            return;
        }
        if (w->ctrl == PE_CTRL_LISTBOX) {
            /* 段階 16: キー操作はキャレットを起点に
             * 動き、キャレットと選択を一緒に移す
             * (LB_SETCARETINDEX で選択と切り離した
             * 後の最初のキー操作が実物と同じになる)。 */
            int base = (w->lb_caret >= 0) ? w->lb_caret
                                          : w->lb_sel;
            if (ev->vk == 0x28) { /* Down */
                int ns = (base < 0) ? 0 : base + 1;
                if (ns < w->lb_count) {
                    w->lb_caret = ns;
                    lb_select(f, ns, 1);
                }
            } else if (ev->vk == 0x26) { /* Up */
                int ns = (base < 0) ? w->lb_count - 1
                                    : base - 1;
                if (ns >= 0 && w->lb_count > 0) {
                    w->lb_caret = ns;
                    lb_select(f, ns, 1);
                }
            }
            return;
        }
        if (w->ctrl == PE_CTRL_COMBOBOX) {
            cb_key(f, ev);
            return;
        }
        if (w->ctrl == PE_CTRL_SCROLLBAR) {
            /* フォーカス中のスクロールバーは方向キーで
             * 通知を送る (段階 8)。コントロール自体は
             * 位置を動かさない。 */
            uint32_t code = 0;
            int have = 1;
            switch (ev->vk) {
            case 0x25: /* Left */
            case 0x26: /* Up */
                code = SB_LINEUP;
                break;
            case 0x27: /* Right */
            case 0x28: /* Down */
                code = SB_LINEDOWN;
                break;
            case 0x21: /* PageUp */
                code = SB_PAGEUP;
                break;
            case 0x22: /* PageDown */
                code = SB_PAGEDOWN;
                break;
            case 0x24: /* Home */
                code = SB_TOP;
                break;
            case 0x23: /* End */
                code = SB_BOTTOM;
                break;
            default:
                have = 0;
                break;
            }
            if (have) {
                sb_notify(f, code, w->sb_pos);
            }
            return;
        }
        if (w->ctrl != PE_CTRL_NONE) {
            return;
        }
        queue_push(win_hwnd(f), WM_KEYDOWN, ev->vk, 0, ev->ch);
        return;
    }
    if (ev->kind != PE_IN_MOUSE) {
        return;
    }
    int moved = (ev->x != g_mouse_x || ev->y != g_mouse_y);
    g_mouse_x = ev->x;
    g_mouse_y = ev->y;
    uint32_t prev = g_mouse_buttons;
    int down_edge = (ev->buttons & 1) && !(prev & 1);
    int up_edge = !(ev->buttons & 1) && (prev & 1);
    int target = win_from_point(ev->x, ev->y);
    if (md_win >= 0 &&
        !(g_sb_drag >= 0 && win_in_subtree(g_sb_drag, md_win)) &&
        (target < 0 || !win_in_subtree(target, md_win))) {
        /* モーダルダイアログの外へのマウスは飲み込む
         * (段階 9)。ドラッグが外で始まっていたら
         * 打ち切る。 */
        if (g_sb_drag >= 0) {
            g_sb_drag = -1;
        }
        g_mouse_buttons = ev->buttons;
        return;
    }
    if (g_sb_drag >= 0) {
        /* つまみのドラッグ継続 (段階 8): 移動で
         * SB_THUMBTRACK、解放で SB_THUMBPOSITION と
         * SB_ENDSCROLL を親へ送る。ドラッグ中の窓が
         * 消えていたら静かに打ち切る。 */
        if (!g_windows[g_sb_drag].used) {
            g_sb_drag = -1;
        } else {
            pe_window *dw = &g_windows[g_sb_drag];
            int vert = (dw->style & SBS_VERT) != 0;
            if (up_edge) {
                sb_notify(g_sb_drag, SB_THUMBPOSITION,
                          g_sb_drag_pos);
                sb_notify(g_sb_drag, SB_ENDSCROLL,
                          g_sb_drag_pos);
                g_sb_drag = -1;
            } else if (moved) {
                int np = sb_drag_pos_at(dw,
                                        vert ? ev->y : ev->x);
                if (np != g_sb_drag_pos) {
                    g_sb_drag_pos = np;
                    sb_notify(g_sb_drag, SB_THUMBTRACK, np);
                }
            }
            g_mouse_buttons = ev->buttons;
            return;
        }
    }
    if (down_edge) {
        /* メニューバーの帯はホストが消費する。 */
        int mb = menu_bar_hit(ev->x, ev->y);
        if (mb >= 0) {
            if (md_win >= 0 && !win_in_subtree(mb, md_win)) {
                /* モーダル中は他人のメニューバーを
                 * 開かない (段階 9)。 */
                g_mouse_buttons = ev->buttons;
                return;
            }
            /* WS_EX_NOACTIVATE の窓はメニューを開いても
             * 手前へ上げない (段階 16)。 */
            if (!win_top_noactivate(mb)) {
                z_raise(mb);
            }
            menu_bar_click(mb, ev->x);
            g_mouse_buttons = ev->buttons;
            return;
        }
    }
    if (down_edge && target >= 0) {
        /* クリックした窓の系統を手前へ上げる。
         * WS_EX_NOACTIVATE の系統 (段階 16) は上げず、
         * この入力の間はアクティブ化・フォーカス
         * 移動もしない (クリック自体の通知は届く)。 */
        int noact = win_top_noactivate(target);
        if (!noact) {
            z_raise(target);
        }
        g_noact_input = noact;
        pe_window *w = &g_windows[target];
        if (w->ctrl == PE_CTRL_LISTBOX) {
            gui_set_focus(target);
            /* 段階 16: 項目ごとの高さで当たり判定し、
             * キャレットもクリック位置へ置く。 */
            int idx = lb_idx_at_y(
                w, (int32_t)(ev->y - w->y - 1));
            if (idx >= 0 && idx < w->lb_count) {
                w->lb_caret = idx;
                /* ダブルクリック判定 (段階 6): 同じ窓の
                 * 同じ項目を間隔内に再び押したら、選択
                 * 通知とは別に LBN_DBLCLK を親へ送る。
                 * 時刻が取れない文脈では判定しない。 */
                uint32_t now = (g_pe_io.tick_ms != NULL)
                                   ? g_pe_io.tick_ms()
                                   : 0;
                int dbl = now != 0 &&
                          g_lb_click_slot == target &&
                          g_lb_click_idx == idx &&
                          now - g_lb_click_tick <= PE_DBLCLK_MS;
                g_lb_click_slot = target;
                g_lb_click_idx = idx;
                g_lb_click_tick = now;
                lb_select(target, idx, 1);
                if (dbl && w->parent >= 0 &&
                    g_windows[w->parent].used) {
                    uint64_t wp =
                        ((uint64_t)LBN_DBLCLK << 16) |
                        (w->ctrl_id & 0xFFFFu);
                    queue_push(win_hwnd(w->parent), WM_COMMAND,
                               wp, win_hwnd(target), 0);
                    g_lb_click_slot = -1;
                    g_lb_click_idx = -1;
                }
            }
        } else if (w->ctrl == PE_CTRL_EDIT) {
            gui_set_focus(target);
        } else if (w->ctrl == PE_CTRL_BUTTON) {
            gui_set_focus(target);
            g_press_win = target;
            ctrl_paint_slot(target);
        } else if (w->ctrl == PE_CTRL_COMBOBOX) {
            /* コンボのクリック (段階 10): SIMPLE は一覧
             * 部分のクリックで項目を選び、編集部は
             * フォーカスだけ。DROPDOWN はボタン部で
             * 開閉し文字部は編集フォーカス、
             * DROPDOWNLIST は全面が開閉の対象。 */
            gui_set_focus(target);
            uint32_t kind = w->style & 3u;
            if (kind == CBS_SIMPLE) {
                int32_t ry = ev->y - w->y;
                if (ry >= PE_CB_EDIT_H) {
                    /* 段階 16: 項目ごとの高さで判定。 */
                    int idx = lb_idx_at_y(
                        w, ry - PE_CB_EDIT_H - 1);
                    if (idx >= 0 && idx < w->lb_count) {
                        cb_set_sel(target, idx, 1);
                    }
                }
            } else {
                int32_t rx = ev->x - w->x;
                int on_btn =
                    rx >= (int32_t)w->w - PE_CB_BTN_W;
                if (kind == CBS_DROPDOWNLIST || on_btn) {
                    if (g_cbdrop.open &&
                        g_cbdrop.win == target) {
                        cb_drop_close(0);
                    } else {
                        cb_drop_open(target);
                    }
                }
            }
        } else if (w->ctrl == PE_CTRL_SCROLLBAR) {
            /* スクロールバーのクリック (段階 8): 矢印と
             * 軌道は通知だけ、つまみはドラッグ開始。
             * 自動繰り返しはしない (1 回の押下に
             * 1 回の通知)。 */
            gui_set_focus(target);
            int vert = (w->style & SBS_VERT) != 0;
            int32_t c = vert ? (ev->y - w->y) : (ev->x - w->x);
            int hit = sb_hit(w, c);
            if (hit == 0) {
                sb_notify(target, SB_LINEUP, w->sb_pos);
            } else if (hit == 1) {
                sb_notify(target, SB_LINEDOWN, w->sb_pos);
            } else if (hit == 3) {
                sb_notify(target, SB_PAGEUP, w->sb_pos);
            } else if (hit == 4) {
                sb_notify(target, SB_PAGEDOWN, w->sb_pos);
            } else if (hit == 2) {
                int32_t a, off, tl;
                sb_geom(w, &a, &off, &tl);
                (void)a;
                (void)tl;
                g_sb_drag = target;
                g_sb_drag_c0 = vert ? ev->y : ev->x;
                g_sb_drag_off0 = off;
                g_sb_drag_pos = w->sb_pos;
            }
        } else if (w->ctrl == PE_CTRL_STATIC) {
            if ((w->style & SS_NOTIFY) != 0 && w->parent >= 0) {
                uint64_t wp = ((uint64_t)STN_CLICKED << 16) |
                              (w->ctrl_id & 0xFFFFu);
                queue_push(win_hwnd(w->parent), WM_COMMAND, wp,
                           win_hwnd(target), 0);
            }
        } else {
            gui_set_focus(target);
            if (w->parent < 0 && !g_noact_input) {
                g_active_win = target;
            }
        }
        g_noact_input = 0;
    }
    if (up_edge && g_press_win >= 0) {
        /* ボタンの押下完了 (ボタンの外で離したら取消)。 */
        int p = g_press_win;
        g_press_win = -1;
        ctrl_paint_slot(p);
        if (target == p) {
            button_click(p);
        }
        g_mouse_buttons = ev->buttons;
        return;
    }
    if (target < 0) {
        target = g_active_win;
    }
    if (target < 0 || !g_windows[target].used) {
        g_mouse_buttons = ev->buttons;
        return;
    }
    pe_window *w = &g_windows[target];
    if (w->ctrl != PE_CTRL_NONE) {
        /* コントロール宛のマウスはホストが消費する。 */
        g_mouse_buttons = ev->buttons;
        return;
    }
    int32_t cx = ev->x - w->x;
    int32_t cy = ev->y - w->y;
    uint64_t lp = (uint64_t)(uint32_t)cx |
                  ((uint64_t)(uint32_t)cy << 16);
    int inside = cx >= 0 && cy >= 0 && cx < (int32_t)w->w &&
                 cy < (int32_t)w->h;
    uint64_t hwnd = win_hwnd(target);
    if (moved || ev->buttons != prev) {
        queue_push(hwnd, WM_MOUSEMOVE,
                   (ev->buttons & 1) ? 1 : 0, lp, 0);
    }
    if (down_edge && inside) {
        queue_push(hwnd, WM_LBUTTONDOWN, 1, lp, 0);
    }
    if (up_edge && inside) {
        queue_push(hwnd, WM_LBUTTONUP, 0, lp, 0);
    }
    g_mouse_buttons = ev->buttons;
}

/* ---- WndProc 呼び出しの状態機械 ---- */

/* 呼び出しを積む。深さ超過は -1 (呼び出し側が失敗を返す)。 */
static int call_push(int api, uint64_t wndproc, uint64_t hwnd,
                     uint32_t msg, uint64_t wp, uint64_t lp,
                     uint64_t preset) {
    if (g_call_len >= PE_CALL_DEPTH) {
        return -1;
    }
    pe_call *c = &g_calls[g_call_len++];
    c->api = api;
    c->wndproc = wndproc;
    c->hwnd = hwnd;
    c->msg = msg;
    c->wp = wp;
    c->lp = lp;
    c->preset = preset;
    c->stage = 0;
    g_yield = PE_GUI_Y_CALL;
    gui_yield_pending = 1;
    return 0;
}

/* ================================================================
 * オーナードロー (27H2 段階 14)
 *
 * LBS_OWNERDRAWFIXED (LISTBOX) と CBS_OWNERDRAWFIXED
 * (CBS_SIMPLE の COMBOBOX) の項目はゲストが描く。
 * 高さは作成時に WM_MEASUREITEM で親へ尋ね、
 * 描画は WM_DRAWITEM で依頼する。どちらも既存の
 * yield/resume のコールバック機構で届ける。
 *
 * 描画の印 (od_*_mask) はホストの描画文脈
 * (ctrl_paint_slot) で立て、実際の配送はゲストへ
 * 戻れる文脈でのみ行う: (1) pe_win32_dispatch の
 * 境界 (同期完了した API の戻り際)、(2)
 * pe_wndproc_returned の戻り際、(3) モーダル
 * ダイアログの dlg_try_deliver。ランナー文脈
 * (入力処理や待ちの取り出し) からは決して直接
 * 呼ばない。
 * ================================================================ */

/* 依頼先 (直属の親) の手続きを引く。親がダイアログ
 * なら DlgProc、登録クラス窓なら WndProc (どちらも
 * 窓の wndproc に入っている)。親が無い・ホスト実装
 * コントロール・手続き無しなら -1。 */
static int od_owner(int slot, uint64_t *proc_out,
                    uint64_t *hwnd_out) {
    pe_window *w = &g_windows[slot];
    int p = w->parent;
    if (p < 0 || !g_windows[p].used) {
        return -1;
    }
    pe_window *pw = &g_windows[p];
    if (pw->ctrl != PE_CTRL_NONE || pw->wndproc == 0) {
        return -1;
    }
    *proc_out = pw->wndproc;
    *hwnd_out = win_hwnd(p);
    return p;
}

/* MEASUREITEMSTRUCT (32 バイト) をゲストヒープに
 * 確保する。コントロールごとに 1 つを使い回す。 */
static uint64_t od_measure_alloc(pe_window *w) {
    if (w->od_measure_ptr != 0) {
        return w->od_measure_ptr;
    }
    uint64_t p = heap_alloc(32);
    if (p == 0 || !compat_ptr_ok(p, 32)) {
        return 0;
    }
    w->od_measure_ptr = p;
    return p;
}

/* MEASUREITEMSTRUCT へ値を書く。itemID は
 * コントロール単位の測定なので -1 (実物と同じ)、
 * itemHeight には現在の行高を入れておき、ゲストが
 * 書き換えた値を戻り際に読み取る。 */
/* ゲストメモリへの読み書き。構造体の配送は
 * ランナー文脈 (カーネルのページテーブルで動く
 * pe_gui_dialog_take) から行われる場合があるため、
 * 直接のポインタ参照ではなく pe_io のフックを
 * 経由する。フックが無ければ同一アドレス空間の
 * 直接アクセス (ホストテスト)。 */
static int od_guest_write(uint64_t va, const void *src,
                          size_t len) {
    if (g_pe_io.guest_write != NULL) {
        return g_pe_io.guest_write(va, src, len);
    }
    memcpy((void *)(uintptr_t)va, src, len);
    return 0;
}

static int od_guest_read(uint64_t va, void *dst,
                         size_t len) {
    if (g_pe_io.guest_read != NULL) {
        return g_pe_io.guest_read(va, dst, len);
    }
    memcpy(dst, (const void *)(uintptr_t)va, len);
    return 0;
}

/* MEASUREITEMSTRUCT (32 バイト) を埋める。
 * 書き込みに失敗したら負 (配送を諦める)。 */
static int od_measure_fill(pe_window *w) {
    uint8_t q[32];
    memset(q, 0, sizeof(q));
    *(uint32_t *)(q + 0) =
        (w->ctrl == PE_CTRL_COMBOBOX) ? ODT_COMBOBOX
                                      : ODT_LISTBOX;
    *(uint32_t *)(q + 4) = (uint32_t)w->ctrl_id;
    *(int32_t *)(q + 8) = -1;
    *(uint32_t *)(q + 12) = 0; /* itemWidth は使わない */
    *(int32_t *)(q + 16) = lb_row_h(w);
    *(uint32_t *)(q + 24) = 0; /* itemData */
    return od_guest_write(w->od_measure_ptr, q, sizeof(q));
}

/* 測定の戻り: ゲストが書いた itemHeight を行高へ
 * 取り込む (1..512 に丸める)。 */
static void od_measure_readback(int wi) {
    pe_window *w = &g_windows[wi];
    if (w->od_measure_ptr == 0 ||
        !compat_ptr_ok(w->od_measure_ptr, 32)) {
        return;
    }
    uint8_t q[32];
    if (od_guest_read(w->od_measure_ptr, q, sizeof(q)) != 0) {
        return;
    }
    int32_t h = *(const int32_t *)(q + 16);
    if (h < 1) {
        h = 1;
    }
    if (h > 512) {
        h = 512;
    }
    w->lb_item_h = h;
}

/* ---- 項目ごとの測定連鎖 (段階 16) ----
 * OWNERDRAWVARIABLE の項目が追加・挿入されるたびに、
 * その項目の WM_MEASUREITEM を所有者へ届ける
 * (itemID = 項目の添字、itemData = その時点の項目
 * データ、itemHeight の初期値は現在の高さ)。配送は
 * 描画と同じくゲストへ戻れる境界だけで行い、連鎖は
 * PE_CALL_MEASURE_ITEM 枠で 1 件ずつ進める。 */

/* 項目単位の MEASUREITEMSTRUCT を埋める。 */
static int od_item_measure_fill(pe_window *w, int idx) {
    uint8_t q[32];
    memset(q, 0, sizeof(q));
    *(uint32_t *)(q + 0) =
        (w->ctrl == PE_CTRL_COMBOBOX) ? ODT_COMBOBOX
                                      : ODT_LISTBOX;
    *(uint32_t *)(q + 4) = (uint32_t)w->ctrl_id;
    *(int32_t *)(q + 8) = idx;
    *(uint32_t *)(q + 12) = 0; /* itemWidth は使わない */
    *(int32_t *)(q + 16) = lb_h_at(w, idx);
    *(uint32_t *)(q + 24) =
        (idx >= 0 && idx < PE_LB_MAX_ITEMS)
            ? w->lb_data[idx]
            : 0;
    return od_guest_write(w->od_measure_ptr, q, sizeof(q));
}

/* 項目測定の戻り: itemHeight を項目の高さへ取り込む
 * (1..512 に丸める)。対象が連鎖の途中で変わって
 * いたら取り込まない。 */
static void od_item_measure_readback(void) {
    int wi = g_cm_slot;
    int idx = g_cm_idx;
    if (wi < 0 || wi >= PE_MAX_WINDOWS || idx < 0 ||
        idx >= PE_LB_MAX_ITEMS) {
        return;
    }
    pe_window *w = &g_windows[wi];
    if (!w->used || w->od_measure_ptr == 0 ||
        !compat_ptr_ok(w->od_measure_ptr, 32)) {
        return;
    }
    uint8_t q[32];
    if (od_guest_read(w->od_measure_ptr, q, sizeof(q)) != 0) {
        return;
    }
    int32_t h = *(const int32_t *)(q + 16);
    if (h < 1) {
        h = 1;
    }
    if (h > 512) {
        h = 512;
    }
    if (idx < w->lb_count) {
        w->lb_hs[idx] = h;
    }
    /* 高さが変わると見えている範囲も変わるので
     * 描き直す (描画の印は paint が立て直す)。 */
    ctrl_paint_slot(wi);
}

/* 測定待ちの項目を 1 件探す。依頼先の無い
 * コントロールの印は落とす。 */
static int od_measure_find(int *slot_out, int *idx_out,
                           int subtree) {
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (!w->used || !lb_is_variable(w) ||
            w->od_measure_mask == 0) {
            continue;
        }
        if (subtree >= 0 && !win_in_subtree(i, subtree)) {
            continue;
        }
        uint64_t proc, ohwnd;
        if (od_owner(i, &proc, &ohwnd) < 0) {
            w->od_measure_mask = 0;
            continue;
        }
        for (int idx = 0; idx < PE_LB_MAX_ITEMS; idx++) {
            if ((w->od_measure_mask & (1u << idx)) == 0) {
                continue;
            }
            if (idx >= w->lb_count) {
                /* 既に消えた項目の印は落とす。 */
                w->od_measure_mask &= ~(1u << idx);
                continue;
            }
            *slot_out = i;
            *idx_out = idx;
            return 1;
        }
    }
    return 0;
}

/* 項目測定の連鎖を 1 件始める。開始したら 1。
 * 描画連鎖・メニュー測定連鎖の最中は始めない。 */
static int od_measure_start_next_sub(uint64_t preset,
                                     int ctx, int subtree) {
    if (g_od_active || g_mm_active) {
        return 0;
    }
    int slot, idx;
    if (!od_measure_find(&slot, &idx, subtree)) {
        return 0;
    }
    pe_window *w = &g_windows[slot];
    uint64_t proc, ohwnd;
    if (od_owner(slot, &proc, &ohwnd) < 0) {
        return 0;
    }
    if (od_measure_alloc(w) == 0) {
        w->od_measure_mask &= ~(1u << idx);
        return 0;
    }
    if (od_item_measure_fill(w, idx) != 0) {
        return 0; /* 構造体を置けない: 次の機会へ */
    }
    if (call_push(PE_CALL_MEASURE_ITEM, proc, ohwnd,
                  WM_MEASUREITEM, w->ctrl_id,
                  w->od_measure_ptr, preset) != 0) {
        return 0; /* 枠が満杯: 印は残し次の機会へ */
    }
    /* 印は配送開始の時点で落とす (描画と同じ)。 */
    w->od_measure_mask &= ~(1u << idx);
    g_cm_active = 1;
    g_cm_ctx = ctx;
    g_cm_subtree = subtree;
    g_cm_slot = slot;
    g_cm_idx = idx;
    return 1;
}

static int od_measure_start_next(uint64_t preset, int ctx) {
    return od_measure_start_next_sub(preset, ctx, -1);
}

/* DRAWITEMSTRUCT (64 バイト) をゲストヒープに
 * 確保する。コントロールごとに 1 つを使い回す。 */
static uint64_t od_draw_alloc(pe_window *w) {
    if (w->od_draw_ptr != 0) {
        return w->od_draw_ptr;
    }
    uint64_t p = heap_alloc(64);
    if (p == 0 || !compat_ptr_ok(p, 64)) {
        return 0;
    }
    w->od_draw_ptr = p;
    return p;
}

/* DRAWITEMSTRUCT へ値を書く。hDC はコントロールの
 * DC なので、ゲストは rcItem の座標 (コントロール
 * 内座標) でそのまま描ける。itemState は現在の
 * 選択・無効・フォーカスから組む実物の値。 */
/* DRAWITEMSTRUCT (64 バイト) を埋める。
 * 書き込みに失敗したら負 (配送を諦める)。 */
static int od_drawitem_fill(int slot, int idx,
                            uint32_t action) {
    pe_window *w = &g_windows[slot];
    uint8_t buf[64];
    uint8_t *q = buf;
    memset(q, 0, sizeof(buf));
    *(uint32_t *)(q + 0) =
        (w->ctrl == PE_CTRL_COMBOBOX) ? ODT_COMBOBOX
                                      : ODT_LISTBOX;
    *(uint32_t *)(q + 4) = (uint32_t)w->ctrl_id;
    *(int32_t *)(q + 8) = idx;
    *(uint32_t *)(q + 12) = action;
    uint32_t st = 0;
    if (idx >= 0 && idx == w->lb_sel) {
        st |= ODS_SELECTED;
    }
    if (!w->enabled) {
        st |= ODS_DISABLED;
    }
    if (g_focus_win == slot) {
        st |= ODS_FOCUS;
    }
    *(uint32_t *)(q + 16) = st;
    *(uint64_t *)(q + 24) = win_hwnd(slot);
    *(uint64_t *)(q + 32) = PE_HDC_BASE + (uint64_t)slot;
    int32_t base = (w->ctrl == PE_CTRL_COMBOBOX)
                       ? PE_CB_EDIT_H
                       : 0;
    int32_t top, bottom;
    if (idx >= 0) {
        /* 段階 16: 表示先頭からの累積高さで置く
         * (固定高では従来と一致)。 */
        top = base + 1 + lb_y_off(w, idx);
        bottom = top + lb_h_at(w, idx);
    } else {
        /* 空の一覧: 一覧領域全体。 */
        top = base + 1;
        bottom = (int32_t)w->h - 1;
        if (bottom < top) {
            bottom = top;
        }
    }
    *(int32_t *)(q + 40) = 1;
    *(int32_t *)(q + 44) = top;
    *(int32_t *)(q + 48) = (int32_t)w->w - 1;
    *(int32_t *)(q + 52) = bottom;
    *(uint32_t *)(q + 56) =
        (idx >= 0 && idx < PE_LB_MAX_ITEMS)
            ? w->lb_data[idx]
            : 0;
    return od_guest_write(w->od_draw_ptr, buf, sizeof(buf));
}

/* コンボの表示部の DRAWITEMSTRUCT を埋める
 * (段階 16、DROPDOWNLIST のオーナードロー)。hDC は
 * コンボ自身の DC、rcItem はボタン部を除いた表示
 * 領域 (コンボ内座標)。itemID は選択中項目 (無ければ
 * -1)、itemState は ODS_FOCUS (フォーカス中) と
 * ODS_DISABLED だけを渡す。 */
static int od_disp_drawitem_fill(int slot) {
    pe_window *w = &g_windows[slot];
    uint8_t buf[64];
    memset(buf, 0, sizeof(buf));
    *(uint32_t *)(buf + 0) = ODT_COMBOBOX;
    *(uint32_t *)(buf + 4) = (uint32_t)w->ctrl_id;
    *(int32_t *)(buf + 8) = w->lb_sel;
    *(uint32_t *)(buf + 12) = ODA_DRAWENTIRE;
    uint32_t st = 0;
    if (!w->enabled) {
        st |= ODS_DISABLED;
    }
    if (g_focus_win == slot) {
        st |= ODS_FOCUS;
    }
    *(uint32_t *)(buf + 16) = st;
    *(uint64_t *)(buf + 24) = win_hwnd(slot);
    *(uint64_t *)(buf + 32) = PE_HDC_BASE + (uint64_t)slot;
    int32_t right = (int32_t)w->w - PE_CB_BTN_W - 1;
    if (right < 2) {
        right = 2;
    }
    *(int32_t *)(buf + 40) = 1;
    *(int32_t *)(buf + 44) = 1;
    *(int32_t *)(buf + 48) = right;
    *(int32_t *)(buf + 52) = PE_CB_EDIT_H - 1;
    *(uint32_t *)(buf + 56) =
        (w->lb_sel >= 0 && w->lb_sel < PE_LB_MAX_ITEMS)
            ? w->lb_data[w->lb_sel]
            : 0;
    return od_guest_write(w->od_draw_ptr, buf, sizeof(buf));
}

/* 開いているドロップ一覧の項目の DRAWITEMSTRUCT を
 * 埋める (段階 16)。hDC はドロップ専用 DC (原点は
 * 一覧の左上)、rcItem は一覧内座標。itemState の
 * ODS_SELECTED は強調中 (hot) の項目に付ける。 */
static int od_drop_drawitem_fill(int idx, uint32_t action) {
    pe_window *w = &g_windows[g_cbdrop.win];
    uint8_t buf[64];
    memset(buf, 0, sizeof(buf));
    *(uint32_t *)(buf + 0) = ODT_COMBOBOX;
    *(uint32_t *)(buf + 4) = (uint32_t)w->ctrl_id;
    *(int32_t *)(buf + 8) = idx;
    *(uint32_t *)(buf + 12) = action;
    uint32_t st = 0;
    if (idx == g_cbdrop.hot) {
        st |= ODS_SELECTED;
    }
    if (!w->enabled) {
        st |= ODS_DISABLED;
    }
    if (g_focus_win == g_cbdrop.win) {
        st |= ODS_FOCUS;
    }
    *(uint32_t *)(buf + 16) = st;
    *(uint64_t *)(buf + 24) = win_hwnd(g_cbdrop.win);
    *(uint64_t *)(buf + 32) = PE_HDC_DROP;
    /* ドロップ DC の座標系を一覧の矩形に合わせる
     * (メニュー DC と同じ流儀)。 */
    g_drop_dc_win.x = g_cbdrop.x;
    g_drop_dc_win.y = g_cbdrop.y;
    g_drop_dc_win.w = g_cbdrop.w;
    g_drop_dc_win.h = g_cbdrop.h;
    int32_t top = 1 + lb_y_off(w, idx);
    *(int32_t *)(buf + 40) = 1;
    *(int32_t *)(buf + 44) = top;
    *(int32_t *)(buf + 48) = (int32_t)g_cbdrop.w - 1;
    *(int32_t *)(buf + 52) = top + lb_h_at(w, idx);
    *(uint32_t *)(buf + 56) =
        (idx >= 0 && idx < PE_LB_MAX_ITEMS)
            ? w->lb_data[idx]
            : 0;
    return od_guest_write(w->od_draw_ptr, buf, sizeof(buf));
}

/* 描画待ちの作業を 1 件探す。見えている項目だけが
 * 対象 (表示先頭より前や画面外の項目は、見える
 * 位置へ来たときに描き直しの印が立つ)。依頼先の
 * 無いコントロールの印は落とす (永遠に届けられ
 * ないため)。subtree が 0 以上なら、その窓の系統
 * の中だけを探す (モーダルダイアログの配送用)。
 * 見つけた作業の種別は g_od_work_kind に入る
 * (0 = 一覧項目 / 空の一覧、1 = コンボの表示部、
 * 2 = ドロップ一覧の項目。段階 16)。ドロップ一覧は
 * 開いている間は待ち文脈で操作が進むため、他の
 * 作業より先に届ける。 */
static int od_find_work(int *slot_out, int *idx_out,
                        uint32_t *act_out, int subtree) {
    if (g_cbdrop.open && g_cbdrop.win >= 0) {
        int ci = g_cbdrop.win;
        pe_window *cw = &g_windows[ci];
        if (cw->used && win_is_owner_draw(cw) &&
            (subtree < 0 || win_in_subtree(ci, subtree)) &&
            (g_cbdrop.od_mask != 0 ||
             g_cbdrop.od_sel_mask != 0)) {
            uint64_t proc, ohwnd;
            if (od_owner(ci, &proc, &ohwnd) < 0) {
                g_cbdrop.od_mask = 0;
                g_cbdrop.od_sel_mask = 0;
            } else {
                uint32_t m = g_cbdrop.od_mask |
                             g_cbdrop.od_sel_mask;
                int fit = lb_fit_count(
                    cw, (int32_t)g_cbdrop.h - 2);
                for (int idx = 0; idx < PE_LB_MAX_ITEMS;
                     idx++) {
                    if ((m & (1u << idx)) == 0) {
                        continue;
                    }
                    if (idx < cw->lb_top ||
                        idx >= cw->lb_top + fit) {
                        continue;
                    }
                    *slot_out = ci;
                    *idx_out = idx;
                    *act_out =
                        (g_cbdrop.od_mask & (1u << idx))
                            ? ODA_DRAWENTIRE
                            : ODA_SELECT;
                    g_od_work_kind = 2;
                    return 1;
                }
            }
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (!w->used || !win_is_owner_draw(w)) {
            continue;
        }
        if (subtree >= 0 && !win_in_subtree(i, subtree)) {
            continue;
        }
        if (w->ctrl == PE_CTRL_COMBOBOX &&
            (w->style & 3u) != CBS_SIMPLE) {
            /* DROPDOWN 系の一覧は閉じている間は存在
             * しない (開いている間は上のドロップ側が
             * 担う)。ここで見るのは DROPDOWNLIST の
             * 表示部の印だけ。 */
            if (!w->od_disp_dirty ||
                (w->style & 3u) != CBS_DROPDOWNLIST) {
                continue;
            }
            uint64_t proc, ohwnd;
            if (od_owner(i, &proc, &ohwnd) < 0) {
                w->od_disp_dirty = 0;
                continue;
            }
            *slot_out = i;
            *idx_out = w->lb_sel;
            *act_out = ODA_DRAWENTIRE;
            g_od_work_kind = 1;
            return 1;
        }
        if (w->od_draw_mask == 0 && w->od_sel_mask == 0 &&
            w->od_foc_mask == 0 && !w->od_empty_dirty) {
            continue;
        }
        uint64_t proc, ohwnd;
        if (od_owner(i, &proc, &ohwnd) < 0) {
            w->od_draw_mask = 0;
            w->od_sel_mask = 0;
            w->od_foc_mask = 0;
            w->od_empty_dirty = 0;
            continue;
        }
        if (w->od_empty_dirty && w->lb_count == 0) {
            *slot_out = i;
            *idx_out = -1;
            *act_out = ODA_DRAWENTIRE;
            g_od_work_kind = 0;
            return 1;
        }
        uint32_t m = w->od_draw_mask | w->od_sel_mask |
                     w->od_foc_mask;
        /* 見えている範囲の項目だけを届ける (範囲外の
         * 項目の rcItem は画面の外になり、実物も
         * 描画を依頼しない)。段階 16 で項目ごとの
         * 高さによる収まり判定に一般化した。 */
        int32_t list_h = (int32_t)w->h -
                         ((w->ctrl == PE_CTRL_COMBOBOX)
                              ? PE_CB_EDIT_H
                              : 0);
        int vis = lb_fit_count(w, list_h - 2);
        if (vis < 1) {
            vis = 1;
        }
        for (int idx = 0; idx < PE_LB_MAX_ITEMS; idx++) {
            if ((m & (1u << idx)) == 0) {
                continue;
            }
            if (idx < w->lb_top || idx >= w->lb_top + vis) {
                continue;
            }
            *slot_out = i;
            *idx_out = idx;
            if (w->od_draw_mask & (1u << idx)) {
                *act_out = ODA_DRAWENTIRE;
            } else if (w->od_sel_mask & (1u << idx)) {
                *act_out = ODA_SELECT;
            } else {
                *act_out = ODA_FOCUS;
            }
            g_od_work_kind = 0;
            return 1;
        }
        /* 印はあるが見えている項目が無い (全て表示
         * 範囲外): 印は残し、次の機会に回す。 */
    }
    return 0;
}

/* WM_DRAWITEM の連鎖を 1 件始める。開始したら 1。
 * preset は連鎖が全部終わったときに確定する戻り値、
 * ctx は完了後の戻り先。印は配送開始の時点で落とす
 * (配送中にゲストが同じ項目を汚したら、新しい印が
 * 立って連鎖が続く)。 */
/* 待ち文脈で届けるべき作業があるか (段階 16):
 * ドロップ一覧が開いている、DROPDOWNLIST の表示部の
 * 印が立っている、可変高項目の測定待ちがある、の
 * いずれか。待ちのたびに走査するので軽く保つ。 */
static int od_wait_work_pending(void) {
    if (g_cbdrop.open) {
        return 1;
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (!w->used) {
            continue;
        }
        if (w->od_disp_dirty) {
            return 1;
        }
        if (lb_is_variable(w) &&
            w->od_measure_mask != 0) {
            return 1;
        }
    }
    return 0;
}

/* 作業種別ごとに配送開始時の印落としを行う
 * (段階 16 で種別が増えたための共通化)。 */
static void od_clear_marks(int kind, pe_window *w,
                           int idx) {
    if (kind == 2) {
        g_cbdrop.od_mask &= ~(1u << idx);
        g_cbdrop.od_sel_mask &= ~(1u << idx);
    } else if (kind == 1) {
        w->od_disp_dirty = 0;
    } else if (idx >= 0) {
        w->od_draw_mask &= ~(1u << idx);
        w->od_sel_mask &= ~(1u << idx);
        w->od_foc_mask &= ~(1u << idx);
    } else {
        w->od_empty_dirty = 0;
    }
}

static int od_start_next_sub(uint64_t preset, int ctx,
                             int subtree) {
    int slot, idx;
    uint32_t act;
    if (!od_find_work(&slot, &idx, &act, subtree)) {
        return 0;
    }
    int kind = g_od_work_kind;
    pe_window *w = &g_windows[slot];
    uint64_t proc, ohwnd;
    if (od_owner(slot, &proc, &ohwnd) < 0) {
        return 0;
    }
    if (od_draw_alloc(w) == 0) {
        /* 構造体を置けない: この項目の印を落として
         * 諦める (無限に再試行しない)。 */
        od_clear_marks(kind, w, idx);
        return 0;
    }
    int fr;
    if (kind == 2) {
        fr = od_drop_drawitem_fill(idx, act);
    } else if (kind == 1) {
        fr = od_disp_drawitem_fill(slot);
    } else {
        fr = od_drawitem_fill(slot, idx, act);
    }
    if (fr != 0) {
        return 0; /* 構造体を置けない: 次の機会へ */
    }
    if (call_push(PE_CALL_DRAWITEM, proc, ohwnd,
                  WM_DRAWITEM, w->ctrl_id, w->od_draw_ptr,
                  preset) != 0) {
        return 0; /* 枠が満杯: 印は残し次の機会へ */
    }
    /* 印は配送開始の時点で落とす。配送中にゲストが
     * 同じ項目を汚したら (選択を変える等)、新しい
     * 印が立って連鎖が続く。 */
    od_clear_marks(kind, w, idx);
    g_od_active = 1;
    g_od_ctx = ctx;
    g_od_slot = slot;
    g_od_idx = idx;
    g_od_kind = kind;
    g_od_subtree = subtree;
    return 1;
}

static int od_start_next(uint64_t preset, int ctx) {
    return od_start_next_sub(preset, ctx, -1);
}

static int menu_od_start_next(uint64_t preset, int ctx);

/* コールバックの戻り際用: 描画待ちがあれば RET の
 * 代わりに連鎖を始める (ランナーの枠は積んである
 * ので CALL_AGAIN にする)。始めたら 1。コントロール
 * の描画待ちが無ければメニューの描画待ちを見る
 * (段階 15)。 */
static int od_flush_or_again(uint64_t preset) {
    if (g_od_active || g_cm_active) {
        return 0;
    }
    /* 項目の測定 (段階 16) を描画より先に届ける:
     * 高さが決まらないと rcItem が定まらない。 */
    if (!od_measure_start_next(preset, OD_CTX_RET) &&
        !od_start_next(preset, OD_CTX_RET) &&
        !menu_od_start_next(preset, OD_CTX_RET)) {
        return 0;
    }
    g_yield = PE_GUI_Y_CALL_AGAIN;
    gui_yield_pending = 1;
    return 1;
}

/* ---- メニューのオーナードロー (段階 15) ----
 * 測定は WM_MEASUREITEM (CtlType = ODT_MENU) を
 * 所有者へ届ける連鎖で、SetMenu / CreateWindowExA /
 * AppendMenuA / TrackPopupMenu の境界で未測定項目を
 * まとめて測る。描画は段階 14 と同じ遅延配送で、
 * 描画・入力文脈では印だけ立て (ポップアップ階層の
 * od_mask / od_sel_mask、バーの menu_od_mask /
 * menu_od_sel_mask)、実際の WM_DRAWITEM はゲストへ
 * 戻れる境界 (API の戻り際、コールバックの戻り際、
 * モーダルの配送点、TrackPopupMenu とメッセージ
 * 待ちの取り出し口) で届ける。 */

/* 配送形の項目 ID: コマンド項目はコマンド ID、
 * サブメニュー項目はサブメニューのハンドル。 */
static uint32_t menu_od_item_id(const pe_menu_item *it) {
    if (it->sub >= 0) {
        return (uint32_t)menu_handle(it->sub);
    }
    return it->id;
}

static void menu_collect_rec(int ms, uint16_t *visited) {
    if (ms < 0 || ms >= PE_MAX_MENUS) {
        return;
    }
    if ((*visited & (uint16_t)(1u << ms)) != 0) {
        return; /* 循環するサブメニュー参照は 1 度だけ */
    }
    *visited = (uint16_t)(*visited | (uint16_t)(1u << ms));
    pe_menu *m = &g_menus[ms];
    if (!m->used) {
        return;
    }
    for (int i = 0; i < m->count; i++) {
        pe_menu_item *it = &m->items[i];
        if (menu_item_od(it) && it->od_h == 0 &&
            g_mm_len < PE_MAX_MENUS * PE_MENU_MAX_ITEMS) {
            g_mm_items[g_mm_len++] = (uint8_t)((ms << 4) | i);
        }
        if (it->sub >= 0) {
            menu_collect_rec(it->sub, visited);
        }
    }
}

static int menu_od_structs_alloc(void) {
    if (g_menu_measure_ptr == 0) {
        g_menu_measure_ptr = heap_alloc(32);
        if (g_menu_measure_ptr == 0) {
            return 0;
        }
    }
    if (g_menu_draw_ptr == 0) {
        g_menu_draw_ptr = heap_alloc(64);
        if (g_menu_draw_ptr == 0) {
            return 0;
        }
    }
    return 1;
}

static int menu_measure_fill(void) {
    int packed = g_mm_items[g_mm_pos];
    int ms = packed >> 4;
    int idx = packed & 15;
    pe_menu *m = &g_menus[ms];
    pe_menu_item *it = &m->items[idx];
    int is_bar = g_mm_owner >= 0 &&
                 g_windows[g_mm_owner].used &&
                 g_windows[g_mm_owner].menu == ms;
    uint8_t buf[32];
    memset(buf, 0, sizeof(buf));
    *(uint32_t *)(buf + 0) = ODT_MENU;
    *(uint32_t *)(buf + 4) = 0; /* CtlID: メニューは 0 */
    *(uint32_t *)(buf + 8) = menu_od_item_id(it);
    *(uint32_t *)(buf + 12) =
        (uint32_t)(is_bar ? menu_text_w(it) + 16
                          : menu_text_w(it) + 40);
    *(uint32_t *)(buf + 16) =
        (uint32_t)(is_bar ? PE_MENUBAR_H : PE_POPUP_ROW_H);
    *(uint32_t *)(buf + 24) = it->data;
    return od_guest_write(g_menu_measure_ptr, buf,
                          sizeof(buf));
}

static void menu_measure_readback(void) {
    if (g_mm_pos < 0 || g_mm_pos >= g_mm_len) {
        return;
    }
    int packed = g_mm_items[g_mm_pos];
    int ms = packed >> 4;
    int idx = packed & 15;
    if (ms < 0 || ms >= PE_MAX_MENUS) {
        return;
    }
    pe_menu *m = &g_menus[ms];
    if (!m->used || idx >= m->count) {
        return;
    }
    uint8_t buf[32];
    if (od_guest_read(g_menu_measure_ptr, buf,
                      sizeof(buf)) != 0) {
        return;
    }
    int32_t wdt = *(int32_t *)(buf + 12);
    int32_t hgt = *(int32_t *)(buf + 16);
    if (wdt < 8) {
        wdt = 8;
    }
    if (wdt > COMPAT_FB_WIDTH) {
        wdt = COMPAT_FB_WIDTH;
    }
    if (hgt < 4) {
        hgt = 4;
    }
    if (hgt > 200) {
        hgt = 200;
    }
    m->items[idx].od_w = (int)wdt;
    m->items[idx].od_h = (int)hgt;
}

/* 未測定のオーナードロー項目の測定連鎖を始める。
 * owner は所有者窓のスロット。post が 1 のとき、
 * 連鎖の完了で g_mm_track_* の TrackPopupMenu を
 * 開く。始めたら 1 (保留は Y_CALL になる。戻り際の
 * 文脈では呼び出し側が CALL_AGAIN へ直す)。 */
static int menu_measure_start(int owner, uint64_t preset,
                              int post) {
    if (g_mm_active || g_od_active || owner < 0 ||
        owner >= PE_MAX_WINDOWS) {
        return 0;
    }
    pe_window *ow = &g_windows[owner];
    if (!ow->used || ow->wndproc == 0) {
        return 0; /* 届け先が無い: 既定寸法のまま */
    }
    g_mm_len = 0;
    g_mm_pos = 0;
    uint16_t visited = 0;
    if (ow->menu >= 0) {
        menu_collect_rec(ow->menu, &visited);
    }
    if (post && g_mm_track_menu >= 0) {
        menu_collect_rec(g_mm_track_menu, &visited);
    }
    if (g_popup.open) {
        for (int li = 0; li < g_popup.n; li++) {
            menu_collect_rec(g_popup.lv[li].menu, &visited);
        }
    }
    if (g_mm_len == 0) {
        return 0;
    }
    if (!menu_od_structs_alloc()) {
        return 0;
    }
    g_mm_owner = owner;
    g_mm_preset = preset;
    g_mm_post = post;
    g_mm_active = 1;
    if (menu_measure_fill() != 0) {
        g_mm_active = 0;
        return 0;
    }
    if (call_push(PE_CALL_MENU_MEASURE, ow->wndproc,
                  win_hwnd(owner), WM_MEASUREITEM, 0,
                  g_menu_measure_ptr, preset) != 0) {
        g_mm_active = 0;
        return 0;
    }
    return 1;
}

/* メニュー木の根に付いている所有者窓を探す
 * (AppendMenuA の測定用)。無ければ -1。 */
static int menu_find_owner(int ms) {
    int parent[PE_MAX_MENUS];
    for (int i = 0; i < PE_MAX_MENUS; i++) {
        parent[i] = -1;
    }
    for (int a = 0; a < PE_MAX_MENUS; a++) {
        if (!g_menus[a].used) {
            continue;
        }
        for (int i = 0; i < g_menus[a].count; i++) {
            int s = g_menus[a].items[i].sub;
            if (s >= 0 && s < PE_MAX_MENUS) {
                parent[s] = a;
            }
        }
    }
    int root = ms;
    int guard = 0;
    while (root >= 0 && parent[root] >= 0 &&
           guard++ < PE_MAX_MENUS) {
        root = parent[root];
    }
    if (root < 0) {
        return -1;
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used && g_windows[i].parent < 0 &&
            g_windows[i].menu == root) {
            return i;
        }
    }
    if (g_popup.open && g_popup.owner >= 0) {
        for (int li = 0; li < g_popup.n; li++) {
            if (g_popup.lv[li].menu == root) {
                return g_popup.owner;
            }
        }
    }
    return -1;
}

/* 描画待ちを 1 件探す。戻り値 0 = 無し、1 =
 * ポップアップ項目、2 = バー項目。subtree が 0 以上
 * なら所有者がその系統の中のものだけ (モーダル
 * ダイアログの配送用)。陳腐化した印 (項目がもう
 * オーナードローでない) はその場で落とす。 */
static int menu_od_find_work(int *owner_out, int *level_out,
                             int *idx_out, uint32_t *act_out,
                             int subtree) {
    if (g_popup.open && g_popup.owner >= 0 &&
        g_popup.owner < PE_MAX_WINDOWS) {
        int ow = g_popup.owner;
        if (g_windows[ow].used &&
            g_windows[ow].wndproc != 0 &&
            (subtree < 0 || win_in_subtree(ow, subtree))) {
            for (int li = 0; li < g_popup.n; li++) {
                pe_popup_level *l = &g_popup.lv[li];
                pe_menu *m = &g_menus[l->menu];
                if (!m->used) {
                    continue;
                }
                for (int i = 0; i < m->count; i++) {
                    uint32_t bit = 1u << i;
                    if ((l->od_mask & bit) == 0 &&
                        (l->od_sel_mask & bit) == 0) {
                        continue;
                    }
                    if (!menu_item_od(&m->items[i])) {
                        l->od_mask &= ~bit;
                        l->od_sel_mask &= ~bit;
                        continue;
                    }
                    *owner_out = ow;
                    *level_out = li;
                    *idx_out = i;
                    *act_out = (l->od_mask & bit) != 0
                                   ? ODA_DRAWENTIRE
                                   : ODA_SELECT;
                    return 1;
                }
            }
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (!w->used || w->menu < 0 || w->wndproc == 0) {
            continue;
        }
        if (w->menu_od_mask == 0 &&
            w->menu_od_sel_mask == 0) {
            continue;
        }
        if (subtree >= 0 && !win_in_subtree(i, subtree)) {
            continue;
        }
        pe_menu *m = &g_menus[w->menu];
        if (!m->used) {
            continue;
        }
        for (int j = 0; j < m->count; j++) {
            uint32_t bit = 1u << j;
            if ((w->menu_od_mask & bit) == 0 &&
                (w->menu_od_sel_mask & bit) == 0) {
                continue;
            }
            if (!menu_item_od(&m->items[j])) {
                w->menu_od_mask &= ~bit;
                w->menu_od_sel_mask &= ~bit;
                continue;
            }
            *owner_out = i;
            *level_out = -1;
            *idx_out = j;
            *act_out = (w->menu_od_mask & bit) != 0
                           ? ODA_DRAWENTIRE
                           : ODA_SELECT;
            return 2;
        }
    }
    return 0;
}

static int menu_od_drawitem_fill(int owner, int level,
                                 int idx, uint32_t action) {
    uint8_t buf[64];
    memset(buf, 0, sizeof(buf));
    pe_menu_item *it;
    uint64_t hdc;
    uint64_t hmenu;
    int32_t rc[4];
    uint32_t st = 0;
    if (level >= 0) {
        pe_popup_level *l = &g_popup.lv[level];
        pe_menu *m = &g_menus[l->menu];
        it = &m->items[idx];
        int top = menu_popup_item_top(m, idx);
        rc[0] = 0;
        rc[1] = top;
        rc[2] = (int32_t)l->w;
        rc[3] = top + menu_popup_item_h(m, idx);
        hdc = PE_HDC_MENU;
        hmenu = menu_handle(l->menu);
        /* メニュー DC の座標系をこの階層に合わせる。 */
        g_menu_dc_win.x = l->x;
        g_menu_dc_win.y = l->y;
        g_menu_dc_win.w = l->w;
        g_menu_dc_win.h = l->h;
        if (l->hot == idx && menu_item_enabled(it)) {
            st |= ODS_SELECTED;
        }
    } else {
        pe_window *w = &g_windows[owner];
        pe_menu *m = &g_menus[w->menu];
        it = &m->items[idx];
        int32_t ix;
        uint32_t iw;
        menu_bar_item_geom(w, idx, &ix, &iw);
        rc[0] = ix;
        rc[1] = 0;
        rc[2] = ix + (int32_t)iw;
        rc[3] = PE_MENUBAR_H;
        hdc = win_hdc(owner);
        hmenu = menu_handle(w->menu);
        if (g_popup.open && g_popup.bar_win == owner &&
            g_popup.bar_item == idx) {
            st |= ODS_SELECTED;
        }
    }
    if ((it->flags & MF_CHECKED) != 0) {
        st |= ODS_CHECKED;
    }
    if ((it->flags & MF_DISABLED) != 0) {
        st |= ODS_DISABLED;
    }
    if ((it->flags & MF_GRAYED) != 0) {
        st |= ODS_GRAYED;
    }
    *(uint32_t *)(buf + 0) = ODT_MENU;
    *(uint32_t *)(buf + 4) = 0; /* CtlID: メニューは 0 */
    *(uint32_t *)(buf + 8) = menu_od_item_id(it);
    *(uint32_t *)(buf + 12) = action;
    *(uint32_t *)(buf + 16) = st;
    *(uint64_t *)(buf + 24) = hmenu;
    *(uint64_t *)(buf + 32) = hdc;
    *(int32_t *)(buf + 40) = rc[0];
    *(int32_t *)(buf + 44) = rc[1];
    *(int32_t *)(buf + 48) = rc[2];
    *(int32_t *)(buf + 52) = rc[3];
    *(uint32_t *)(buf + 56) = it->data;
    return od_guest_write(g_menu_draw_ptr, buf,
                          sizeof(buf));
}

/* WM_DRAWITEM の連鎖を 1 件始める (メニュー版)。
 * 印は配送開始の時点で落とす (段階 14 と同じ)。 */
static int menu_od_start_next_sub(uint64_t preset, int ctx,
                                  int subtree) {
    int owner, level, idx;
    uint32_t act;
    /* 測定連鎖の最中は描画を始めない。g_od_active の
     * 検査はしない: 連鎖の継続 (DRAWITEM の戻り際)
     * からも呼ばれるためで、二重開始の防止は呼び出し
     * 側の境界 (od_flush_or_again 等) が担う。 */
    if (g_mm_active) {
        return 0;
    }
    if (menu_od_find_work(&owner, &level, &idx, &act,
                          subtree) == 0) {
        return 0;
    }
    if (!menu_od_structs_alloc()) {
        return 0;
    }
    pe_window *ow = &g_windows[owner];
    if (menu_od_drawitem_fill(owner, level, idx, act) != 0) {
        return 0; /* 構造体を置けない: 次の機会へ */
    }
    if (call_push(PE_CALL_DRAWITEM, ow->wndproc,
                  win_hwnd(owner), WM_DRAWITEM, 0,
                  g_menu_draw_ptr, preset) != 0) {
        return 0; /* 枠が満杯: 印は残し次の機会へ */
    }
    if (level >= 0) {
        g_popup.lv[level].od_mask &= ~(1u << idx);
        g_popup.lv[level].od_sel_mask &= ~(1u << idx);
    } else {
        ow->menu_od_mask &= ~(1u << idx);
        ow->menu_od_sel_mask &= ~(1u << idx);
    }
    g_od_active = 1;
    g_od_ctx = ctx;
    g_od_menu = 1;
    g_od_menu_level = level;
    g_od_slot = owner;
    g_od_idx = idx;
    g_od_subtree = subtree;
    return 1;
}

static int menu_od_start_next(uint64_t preset, int ctx) {
    return menu_od_start_next_sub(preset, ctx, -1);
}

/* v が anc の系統 (自身と子孫) に入るか。 */
static int win_in_subtree(int v, int anc) {
    int s = v;
    int guard = 0;
    while (s >= 0 && guard++ < PE_MAX_WINDOWS) {
        if (s == anc) {
            return 1;
        }
        s = g_windows[s].used ? g_windows[s].parent : -1;
    }
    return 0;
}

/* 絶対座標の矩形と重なる窓 (exclude の系統を除く) を
 * 全部 dirty にする (段階 7、窓の移動と z 順序変更で
 * 露出した部分の描き直し用)。アプリ窓は WM_PAINT、
 * コントロールは gui_try_message がその場で描く。 */
static void damage_rect(int32_t x, int32_t y, uint32_t fw,
                        uint32_t fh, int exclude) {
    for (int v = 0; v < PE_MAX_WINDOWS; v++) {
        if (!g_windows[v].used || !g_windows[v].visible) {
            continue;
        }
        if (exclude >= 0 && win_in_subtree(v, exclude)) {
            continue;
        }
        pe_window *o = &g_windows[v];
        if (o->x >= x + (int32_t)fw ||
            o->x + (int32_t)o->w <= x ||
            o->y >= y + (int32_t)fh ||
            o->y + (int32_t)o->h <= y) {
            continue;
        }
        o->dirty = 1;
    }
}

/* 窓を実際に消す (WM_DESTROY の呼び出しが終わってから)。
 * 子窓は親と一緒に消える (先に子から消す)。 */
static void win_free(int i) {
    /* ダイアログ窓が消えたら登録側へ知らせる (段階 9)。 */
    dlg_on_win_free(i);
    if (g_popup.open &&
        (g_popup.owner == i || g_popup.bar_win == i)) {
        /* 死ぬ窓のポップアップは状態だけ畳む。 */
        g_popup.open = 0;
        g_popup.n = 0;
        g_popup.bar_win = -1;
        g_popup.bar_item = -1;
        g_popup.track = 0;
        g_popup.done = 0;
    }
    for (int k = 0; k < PE_MAX_WINDOWS; k++) {
        if (g_windows[k].used && g_windows[k].parent == i) {
            win_free(k);
        }
    }
    pe_window *w = &g_windows[i];
    int32_t fx = w->x, fy = w->y;
    uint32_t fw = w->w, fh = w->h;
    int was_top = (w->parent < 0);
    /* 残像を消す: 手前の窓に遮られる分は残し、それ以外
     * を黒で塗る (段階 6)。 */
    fill_abs_clipped(fx, fy, fw, fh, 0x000000, i);
    /* 露出した窓へ被害を知らせる: この窓より奥にあって
     * 矩形が重なる窓は描き直しが要る。コントロールは
     * その場で、アプリ窓は dirty で WM_PAINT を待つ。 */
    int dmg_ctrl[PE_MAX_WINDOWS];
    int ndmg = 0;
    for (int v = 0; v < PE_MAX_WINDOWS; v++) {
        if (v == i || !g_windows[v].used) {
            continue;
        }
        pe_window *o = &g_windows[v];
        if (o->x >= fx + (int32_t)fw || o->x + (int32_t)o->w <= fx ||
            o->y >= fy + (int32_t)fh || o->y + (int32_t)o->h <= fy) {
            continue;
        }
        if (!win_occludes(i, v)) {
            continue; /* 手前の窓は無傷 */
        }
        if (o->ctrl != PE_CTRL_NONE) {
            dmg_ctrl[ndmg++] = v;
        } else {
            o->dirty = 1;
        }
    }
    if (was_top) {
        z_remove(i);
    }
    const compat_ext_io *e = gui_ext();
    memset(w, 0, sizeof(*w));
    for (int d = 0; d < ndmg; d++) {
        ctrl_paint_slot(dmg_ctrl[d]);
    }
    if (e != NULL && e->fb_flush != NULL) {
        e->fb_flush();
    }
    if (g_focus_win == i) {
        g_focus_win = -1;
    }
    if (g_press_win == i) {
        g_press_win = -1;
    }
    /* 段階 7: 死ぬ窓のタイマーは止め、クリップボードを
     * 開いたままなら閉じる (内容は残る)。 */
    timer_kill_window(i);
    if (g_clip_owner == i) {
        g_clip_open = 0;
        g_clip_owner = -1;
    }
    if (g_lb_click_slot == i) {
        g_lb_click_slot = -1;
        g_lb_click_idx = -1;
    }
    /* 段階 8: ドラッグ中のスクロールバーが死んだら
     * ドラッグを打ち切る。 */
    if (g_sb_drag == i) {
        g_sb_drag = -1;
    }
    /* 段階 10: ドロップ中のコンボが死んだら一覧を
     * 畳む (領域はこの窓の消去で一緒に消える)。 */
    if (g_cbdrop.open && g_cbdrop.win == i) {
        g_cbdrop.open = 0;
        g_cbdrop.win = -1;
        g_cbdrop.hot = -1;
        g_cbdrop.press = -1;
    }
    if (g_active_win == i) {
        g_active_win = -1;
        /* 重なり順で一番手前のトップレベル窓を active に。 */
        for (int k = g_z_len - 1; k >= 0; k--) {
            int s = g_zorder[k];
            if (g_windows[s].used && g_windows[s].visible) {
                g_active_win = s;
                break;
            }
        }
        if (g_focus_win < 0) {
            g_focus_win = g_active_win;
        }
    }
}

/* ================================================================
 * CRT のゲスト呼び出し列 (段階 C2)
 *
 * _initterm / _initterm_e の初期化子列と、exit / _cexit
 * の atexit ハンドラ列は、ディスパッチの中からゲスト
 * 関数を呼ばなければならない。WndProc と同じ受け渡し
 * (PE_CALL_CRTSEQ 枠 + yield) を使い、1 件ずつ呼んで
 * 戻るたびに次へ進む。列の途中でゲストが例外を起こせ
 * ば、通常の封じ込め (ゲスト終了) がそのまま効く。
 * ================================================================ */
#define PE_CALL_CRTSEQ 10 /* CRT の初期化子 / 終了ハンドラ */

#define CRT_SEQ_NONE 0
#define CRT_SEQ_INITTERM 1
#define CRT_SEQ_INITTERM_E 2
#define CRT_SEQ_ATEXIT 3  /* exit: 列の後に終了する */
#define CRT_SEQ_CEXIT 4   /* _cexit: 列の後に 0 を返す */
#define CRT_SEQ_RAISE 5   /* raise: ハンドラを 1 回呼ぶ */

static int g_crt_seq;
static uint64_t g_crt_seq_cur; /* initterm の現在位置 */
static uint64_t g_crt_seq_end; /* initterm の終端 */
static uint32_t g_crt_exit_code;
static int g_crt_raise_sig;

/* atexit の表 (登録順に積み、逆順に実行する)。 */
#define PE_ATEXIT_MAX 32
static uint64_t g_atexit[PE_ATEXIT_MAX];
static int g_atexit_len;

/* initterm の次の非 NULL エントリを探し、あれば
 * g_crt_seq_cur をその位置に合わせて関数を返す。 */
static int crt_initterm_next(uint64_t *fn) {
    while (g_crt_seq_cur < g_crt_seq_end) {
        if (!compat_ptr_ok(g_crt_seq_cur, 8)) {
            return 0;
        }
        uint64_t v =
            *(const uint64_t *)(uintptr_t)g_crt_seq_cur;
        if (v != 0) {
            *fn = v;
            return 1;
        }
        g_crt_seq_cur += 8;
    }
    return 0;
}

/* atexit の次のハンドラ (逆順) を取り出す。 */
static int crt_atexit_next(uint64_t *fn) {
    if (g_atexit_len <= 0) {
        return 0;
    }
    *fn = g_atexit[--g_atexit_len];
    return 1;
}

/* initterm 列の開始。開始できたら 1 (yield 中)、
 * 呼ぶものが無ければ 0、引数不正は -1。 */
static int crt_begin_initterm(uint64_t begin, uint64_t end,
                              int e_variant) {
    if (begin == 0 || end < begin ||
        ((end - begin) & 7) != 0 ||
        (end - begin) / 8 > 4096 ||
        !compat_ptr_ok(begin, (size_t)(end - begin))) {
        return -1;
    }
    if (g_crt_seq != CRT_SEQ_NONE) {
        return -1; /* 列の実行中の再入は失敗させる */
    }
    g_crt_seq = e_variant ? CRT_SEQ_INITTERM_E
                          : CRT_SEQ_INITTERM;
    g_crt_seq_cur = begin;
    g_crt_seq_end = end;
    uint64_t fn;
    if (!crt_initterm_next(&fn)) {
        g_crt_seq = CRT_SEQ_NONE;
        return 0;
    }
    if (call_push(PE_CALL_CRTSEQ, fn, 0, 0, 0, 0, 0) != 0) {
        g_crt_seq = CRT_SEQ_NONE;
        return -1;
    }
    return 1;
}

/* exit / _cexit の開始。ハンドラがあれば 1 (yield 中)、
 * 無ければその場で完了して 0 (exit の場合は終了合図を
 * 立ててある)。 */
static int crt_begin_exit(uint32_t code, int do_exit) {
    if (g_crt_seq == CRT_SEQ_ATEXIT) {
        /* 終了ハンドラの中からの exit は即終了させる
         * (実物でも未定義寄りの扱い。列を壊さない)。 */
        compat_exit_pending = 1;
        compat_exit_code = (int)(code & 0x7FFFFFFF);
        return 0;
    }
    if (g_crt_seq != CRT_SEQ_NONE) {
        return -1;
    }
    g_crt_seq = do_exit ? CRT_SEQ_ATEXIT : CRT_SEQ_CEXIT;
    g_crt_exit_code = code;
    uint64_t fn;
    if (crt_atexit_next(&fn)) {
        if (call_push(PE_CALL_CRTSEQ, fn, 0, 0, 0, 0, 0) ==
            0) {
            return 1;
        }
    }
    g_crt_seq = CRT_SEQ_NONE;
    if (do_exit) {
        compat_exit_pending = 1;
        compat_exit_code = (int)(code & 0x7FFFFFFF);
    }
    return 0;
}

/* raise の開始: 登録済みハンドラを 1 回だけ呼ぶ。 */
static int crt_begin_raise(int sig, uint64_t handler) {
    if (g_crt_seq != CRT_SEQ_NONE) {
        return -1;
    }
    g_crt_seq = CRT_SEQ_RAISE;
    g_crt_raise_sig = sig;
    if (call_push(PE_CALL_CRTSEQ, handler, (uint64_t)sig, 0,
                  0, 0, 0) != 0) {
        g_crt_seq = CRT_SEQ_NONE;
        return -1;
    }
    return 1;
}

/* PE_CALL_CRTSEQ の戻り。列を 1 つ進め、続きがあれば
 * CALL_AGAIN、終われば戻り先を確定する (exit の完了は
 * 終了合図で、戻り先は無い)。 */
static int64_t crt_seq_returned(uint64_t result) {
    if (g_crt_seq == CRT_SEQ_INITTERM ||
        g_crt_seq == CRT_SEQ_INITTERM_E) {
        if (g_crt_seq == CRT_SEQ_INITTERM_E && result != 0) {
            g_crt_seq = CRT_SEQ_NONE;
            g_final_result = result;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        g_crt_seq_cur += 8;
        uint64_t fn;
        if (crt_initterm_next(&fn) &&
            call_push(PE_CALL_CRTSEQ, fn, 0, 0, 0, 0, 0) ==
                0) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            gui_yield_pending = 1;
            return 0;
        }
        g_crt_seq = CRT_SEQ_NONE;
        g_final_result = 0;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (g_crt_seq == CRT_SEQ_ATEXIT ||
        g_crt_seq == CRT_SEQ_CEXIT) {
        uint64_t fn;
        if (crt_atexit_next(&fn) &&
            call_push(PE_CALL_CRTSEQ, fn, 0, 0, 0, 0, 0) ==
                0) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            gui_yield_pending = 1;
            return 0;
        }
        int was_exit = (g_crt_seq == CRT_SEQ_ATEXIT);
        uint32_t code = g_crt_exit_code;
        g_crt_seq = CRT_SEQ_NONE;
        if (was_exit) {
            compat_exit_pending = 1;
            compat_exit_code = (int)(code & 0x7FFFFFFF);
            g_yield = PE_GUI_Y_NONE;
            return 0;
        }
        g_final_result = 0;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (g_crt_seq == CRT_SEQ_RAISE) {
        int sig = g_crt_raise_sig;
        g_crt_seq = CRT_SEQ_NONE;
        if (sig == 22 || sig == 6) {
            /* SIGABRT (互換値 6 も受ける): ハンドラの
             * 戻りの後は終了する */
            compat_exit_pending = 1;
            compat_exit_code = 3;
            g_yield = PE_GUI_Y_NONE;
            return 0;
        }
        g_final_result = 0;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    g_final_result = 0;
    g_yield = PE_GUI_Y_RET;
    gui_yield_pending = 1;
    return 0;
}

int64_t pe_wndproc_returned(compat_regs *r) {
    /* 起動列の TLS コールバックの戻り (段階 C2)。呼び
     * 出し枠は積まれていないので、最初に処理する。 */
    if (g_startup_inflight && g_call_len == 0) {
        /* ネストした呼び出し (DllMain の中からの
         * _initterm の初期化子など、段階 C5 で発生)
         * の戻りは起動列の戻りではない。呼び出し枠が
         * 空のときだけ起動呼び出し本人の戻りとして
         * 受ける。 */
        g_startup_inflight = 0;
        g_startup_last_result = r->r10;
        g_yield = PE_GUI_Y_STARTUP_RET;
        gui_yield_pending = 1;
        return 0;
    }
    /* DLL サービスの DllMain / TLS コールバックの戻り
     * (段階 C5)。 */
    if (g_dllsvc_inflight &&
        g_call_len == g_dllsvc_call_len_mark) {
        g_dllsvc_inflight = 0;
        return dllsvc_call_returned(r->r10);
    }
    /* SEH のフィルタ / ハンドラの戻り (段階 C5)。 */
    if (g_exn_inflight &&
        g_call_len == g_exn_call_len_mark) {
        g_exn_inflight = 0;
        return exn_call_returned(r->r10);
    }
    if (g_pe == NULL || g_call_len <= 0) {
        return -COMPAT_ENOSYS;
    }
    uint64_t result = r->r10;
    pe_call *c = &g_calls[g_call_len - 1];
    if (c->api == PE_CALL_CREATE && c->stage == 0) {
        /* WM_NCCREATE の結果: 0 なら作成を中止する。 */
        int wi = win_index(c->hwnd);
        if (result == 0 || wi < 0) {
            if (wi >= 0) {
                win_free(wi);
            }
            g_final_result = 0;
            g_call_len--;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        c->stage = 1;
        c->msg = WM_CREATE;
        /* WM_CREATE の lParam は CREATESTRUCT のまま。
         * 止まっている CreateWindow の文脈は積んである
         * ので、継続として知らせる。 */
        g_yield = PE_GUI_Y_CALL_AGAIN;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_CREATE) {
        /* WM_CREATE の結果: -1 なら窓を壊して失敗。 */
        int wi = win_index(c->hwnd);
        uint64_t fin;
        if ((int64_t)result == -1) {
            if (wi >= 0) {
                win_free(wi);
            }
            fin = 0;
        } else {
            fin = c->hwnd;
        }
        g_call_len--;
        /* 段階 15: 付けられたメニューに未測定の
         * オーナードロー項目があれば、戻る前に測定
         * 連鎖で届ける。 */
        if (fin != 0 && wi >= 0 &&
            menu_measure_start(wi, fin, 0)) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            gui_yield_pending = 1;
            return 0;
        }
        /* 段階 14: 子のオーナードロー描画待ちが
         * あれば、戻る前に連鎖で届ける。 */
        if (fin != 0 && od_flush_or_again(fin)) {
            return 0;
        }
        g_final_result = fin;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_CRTSEQ) {
        /* CRT の初期化子 / 終了ハンドラ / raise の戻り
         * (段階 C2)。列の進行は crt_seq_returned が担う。 */
        g_call_len--;
        return crt_seq_returned(result);
    }
    if (c->api == PE_CALL_MENU_MEASURE) {
        /* メニュー項目の WM_MEASUREITEM の戻り
         * (段階 15): 寸法を読み戻し、次の項目へ
         * 進む。全部終わったら、開始した API の
         * 戻り値を確定するか (post 0)、TrackPopupMenu
         * のポップアップを開く (post 1)。 */
        uint64_t preset = g_mm_preset;
        int post = g_mm_post;
        int owner = g_mm_owner;
        g_call_len--;
        menu_measure_readback();
        g_mm_pos++;
        if (owner < 0 || owner >= PE_MAX_WINDOWS ||
            !g_windows[owner].used ||
            g_windows[owner].wndproc == 0) {
            /* 所有者が途中で壊れた: 連鎖を畳む。
             * TrackPopupMenu は 0 (失敗) で返す:
             * ポップアップ待ちの完了として畳む
             * (RET で戻すと枠の対応が壊れる)。 */
            g_mm_active = 0;
            if (post) {
                g_popup.track = 1;
                g_popup.done = 1;
                g_popup.result = 0;
                g_final_result = 0;
                g_yield = PE_GUI_Y_POPUPMENU;
                gui_yield_pending = 1;
                return 0;
            }
            g_final_result = preset;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        while (g_mm_pos < g_mm_len) {
            int packed = g_mm_items[g_mm_pos];
            int ms = packed >> 4;
            int idx = packed & 15;
            if (ms >= 0 && ms < PE_MAX_MENUS &&
                g_menus[ms].used &&
                idx < g_menus[ms].count) {
                break;
            }
            g_mm_pos++; /* 途中で壊れたメニューは飛ばす */
        }
        if (g_mm_pos < g_mm_len &&
            menu_measure_fill() == 0 &&
            call_push(PE_CALL_MENU_MEASURE,
                      g_windows[owner].wndproc,
                      win_hwnd(owner), WM_MEASUREITEM, 0,
                      g_menu_measure_ptr, preset) == 0) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            gui_yield_pending = 1;
            return 0;
        }
        g_mm_active = 0;
        if (post) {
            /* 測定が済んだのでポップアップを開く。 */
            g_popup.owner = owner;
            g_popup.bar_win = -1;
            g_popup.bar_item = -1;
            g_popup.track = 1;
            g_popup.track_flags = g_mm_track_flags;
            g_popup.done = 0;
            g_popup.result = 0;
            popup_open_level(0, g_mm_track_menu,
                             g_mm_track_x, g_mm_track_y);
            g_yield = PE_GUI_Y_POPUPMENU;
            gui_yield_pending = 1;
            return 0;
        }
        if (od_flush_or_again(preset)) {
            return 0;
        }
        g_final_result = preset;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_MEASURE) {
        /* 作成時の WM_MEASUREITEM の戻り (段階 14):
         * ゲストが書いた itemHeight を行高へ取り込み、
         * CreateWindow の戻り値 (コントロールの
         * ハンドル) を確定する。初期描画の DRAWITEM
         * 待ちがあれば続けて届ける。 */
        int wi = win_index(c->preset);
        uint64_t preset = c->preset;
        g_call_len--;
        if (wi >= 0) {
            od_measure_readback(wi);
            /* 測定で高さが変わったので描き直す
             * (印の立て直し)。 */
            ctrl_paint_slot(wi);
        }
        if (od_flush_or_again(preset)) {
            return 0;
        }
        g_final_result = preset;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_MEASURE_ITEM) {
        /* 項目単位の WM_MEASUREITEM の戻り (段階 16):
         * 高さを読み戻し、残りの測定待ちを続けて
         * 届け、全部終わったら連鎖開始時の文脈へ
         * 戻る (描画連鎖と同じ戻り方)。 */
        uint64_t preset = c->preset;
        int ctx = g_cm_ctx;
        int subtree = g_cm_subtree;
        g_call_len--;
        od_item_measure_readback();
        g_cm_active = 0;
        g_cm_slot = -1;
        g_cm_idx = -1;
        if (od_measure_start_next_sub(preset, ctx,
                                      subtree)) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            gui_yield_pending = 1;
            return 0;
        }
        /* 測定で高さが決まったので、溜まっていた
         * 描画があればこの場で続けて届ける。 */
        if (ctx == OD_CTX_RET &&
            od_flush_or_again(preset)) {
            return 0;
        }
        if (ctx == OD_CTX_DIALOGBOX) {
            g_yield = PE_GUI_Y_DIALOGBOX;
            gui_yield_pending = 1;
            return 0;
        }
        if (ctx == OD_CTX_POPUPMENU) {
            g_yield = PE_GUI_Y_POPUPMENU;
            gui_yield_pending = 1;
            return 0;
        }
        if (ctx == OD_CTX_WAIT) {
            g_yield = PE_GUI_Y_WAIT;
            gui_yield_pending = 1;
            return 0;
        }
        g_final_result = preset;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_DESTROY) {
        int wi = win_index(c->hwnd);
        g_final_result = c->preset;
        g_call_len--;
        if (wi >= 0) {
            win_free(wi);
        }
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_DLGINIT) {
        if (c->stage == 1) {
            /* モードレスの測定段 (段階 14): 高さを
             * 読み戻し、次の測定か WM_INITDIALOG へ
             * 進む。 */
            int child = (int)c->preset;
            uint64_t dhwnd = c->hwnd;
            g_call_len--;
            if (child >= 0 && g_windows[child].used) {
                od_measure_readback(child);
            }
            int di = dlg_by_hwnd(dhwnd);
            if (di < 0 || g_dlgs[di].ended) {
                g_final_result = 0;
                g_yield = PE_GUI_Y_RET;
                gui_yield_pending = 1;
                return 0;
            }
            g_dlgs[di].measure_pos++;
            if (dlg_push_init_step(di)) {
                g_yield = PE_GUI_Y_CALL_AGAIN;
                gui_yield_pending = 1;
                return 0;
            }
            g_final_result = 0;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        /* モードレスダイアログの WM_INITDIALOG 完了:
         * CreateDialog の戻り値は hwnd (途中で壊されて
         * いたら 0)。子のオーナードロー描画待ちが
         * あれば戻る前に届ける (段階 14)。 */
        int wi = win_index(c->hwnd);
        uint64_t fin = (wi >= 0) ? c->hwnd : 0;
        g_call_len--;
        if (fin != 0 && od_flush_or_again(fin)) {
            return 0;
        }
        g_final_result = fin;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_DIALOG) {
        if (c->stage == 1) {
            /* モーダルの測定段 (段階 14): 高さを
             * 読み戻し、次の測定か WM_INITDIALOG へ
             * 進む。枠の扱いは通常の配送と同じ
             * (畳んでから積み直し、CALL_AGAIN)。 */
            int child = (int)c->preset;
            uint64_t dhwnd2 = c->hwnd;
            g_call_len--;
            if (child >= 0 && g_windows[child].used) {
                od_measure_readback(child);
            }
            int di2 = dlg_by_hwnd(dhwnd2);
            if (di2 < 0 || g_dlgs[di2].ended) {
                int64_t res = (di2 >= 0)
                                  ? g_dlgs[di2].result
                                  : 0;
                if (di2 >= 0) {
                    dlg_close(di2);
                }
                g_final_result = (uint64_t)res;
                g_yield = PE_GUI_Y_RET;
                gui_yield_pending = 1;
                return 0;
            }
            g_dlgs[di2].measure_pos++;
            if (dlg_push_init_step(di2)) {
                g_yield = PE_GUI_Y_CALL_AGAIN;
                gui_yield_pending = 1;
                return 0;
            }
            g_yield = PE_GUI_Y_DIALOGBOX;
            gui_yield_pending = 1;
            return 0;
        }
        /* モーダルダイアログの DlgProc から戻った。
         * EndDialog 済み (または窓が消えた) なら
         * ダイアログを畳んで DialogBox の戻り値を
         * 確定し、まだなら次の通知を続けて届けるか、
         * モーダル待ち (PE_GUI_Y_DIALOGBOX) へ移る。
         * 呼び出し枠はここで 1 つ畳み、続けて届ける
         * 場合は dlg_try_deliver が新しい枠を積む
         * (ランナー側の枠は最初の CALL で積んだ
         * 1 つだけが残る)。 */
        uint64_t dhwnd = c->hwnd;
        g_call_len--;
        int di = dlg_by_hwnd(dhwnd);
        if (di < 0 || g_dlgs[di].ended) {
            int64_t res = (di >= 0) ? g_dlgs[di].result : 0;
            if (di >= 0) {
                dlg_close(di);
            }
            g_final_result = (uint64_t)res;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        if (g_quit_set) {
            /* 終了通知が立っていたらダイアログも
             * 終わる (フラグは外側のループのために
             * 残す)。 */
            g_dlgs[di].ended = 1;
            g_dlgs[di].result = 0;
            dlg_close(di);
            g_final_result = 0;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        if (dlg_try_deliver(di)) {
            return 0;
        }
        g_yield = PE_GUI_Y_DIALOGBOX;
        gui_yield_pending = 1;
        return 0;
    }
    if (c->api == PE_CALL_DRAWITEM) {
        /* WM_DRAWITEM の戻り (段階 14): 印は配送開始
         * 時点で落としてある。残りの描画待ちを続けて
         * 届け、全部終わったら連鎖開始時の文脈へ
         * 戻る (RET なら preset を確定、モーダルなら
         * ダイアログ待ちへ)。 */
        uint64_t preset = c->preset;
        g_call_len--;
        g_od_slot = -1;
        g_od_idx = -1;
        g_od_kind = 0; /* 作業種別は配送開始時に消費 */
        if (g_od_menu) {
            /* メニュー項目の WM_DRAWITEM の戻り
             * (段階 15): 残りの描画待ちを続けて
             * 届け、終わったら開始時の文脈へ戻る。 */
            if (menu_od_start_next_sub(preset, g_od_ctx,
                                       g_od_subtree)) {
                g_yield = PE_GUI_Y_CALL_AGAIN;
                gui_yield_pending = 1;
                return 0;
            }
            {
                const compat_ext_io *e = gui_ext();
                if (e != NULL && e->fb_flush != NULL) {
                    e->fb_flush();
                }
            }
            g_od_active = 0;
            g_od_menu = 0;
            g_od_menu_level = -1;
            g_od_subtree = -1;
            if (g_od_ctx == OD_CTX_DIALOGBOX) {
                g_yield = PE_GUI_Y_DIALOGBOX;
                gui_yield_pending = 1;
                return 0;
            }
            if (g_od_ctx == OD_CTX_POPUPMENU) {
                g_yield = PE_GUI_Y_POPUPMENU;
                gui_yield_pending = 1;
                return 0;
            }
            if (g_od_ctx == OD_CTX_WAIT) {
                g_yield = PE_GUI_Y_WAIT;
                gui_yield_pending = 1;
                return 0;
            }
            g_final_result = preset;
            g_yield = PE_GUI_Y_RET;
            gui_yield_pending = 1;
            return 0;
        }
        if (od_start_next_sub(preset, g_od_ctx,
                              g_od_subtree)) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            gui_yield_pending = 1;
            return 0;
        }
        /* 連鎖の終わり: ゲストが描いた内容を画面へ
         * 反映する。提示は fb_flush 駆動のため、これが
         * 無いと描画が次のホスト描画 (白塗り) の後ろに
         * 隠れて見えない (実機検証で確認した不具合)。 */
        {
            const compat_ext_io *e = gui_ext();
            if (e != NULL && e->fb_flush != NULL) {
                e->fb_flush();
            }
        }
        g_od_active = 0;
        g_od_subtree = -1;
        if (g_od_ctx == OD_CTX_DIALOGBOX) {
            g_yield = PE_GUI_Y_DIALOGBOX;
            gui_yield_pending = 1;
            return 0;
        }
        /* 段階 16: ドロップ一覧の描画連鎖は待ち文脈
         * (WAIT) とポップアップ文脈から始まる。
         * 終わったらそれぞれの待ちへ戻る。 */
        if (g_od_ctx == OD_CTX_POPUPMENU) {
            g_yield = PE_GUI_Y_POPUPMENU;
            gui_yield_pending = 1;
            return 0;
        }
        if (g_od_ctx == OD_CTX_WAIT) {
            g_yield = PE_GUI_Y_WAIT;
            gui_yield_pending = 1;
            return 0;
        }
        g_final_result = preset;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
    /* DISPATCH / SEND: WndProc の戻り値がそのまま結果。
     * UPDATE: preset (TRUE)。段階 14: オーナー
     * ドローの描画待ちがあれば、戻る前に連鎖で
     * 届ける (結果は preset として保持する)。 */
    {
        uint64_t fin = (c->api == PE_CALL_UPDATE)
                           ? c->preset
                           : result;
        g_call_len--;
        if (od_flush_or_again(fin)) {
            return 0;
        }
        g_final_result = fin;
        g_yield = PE_GUI_Y_RET;
        gui_yield_pending = 1;
        return 0;
    }
}

/* ================================================================
 * ダイアログテンプレート (27H2 段階 9)
 *
 * DialogBoxParamA / DialogBoxIndirectParamA /
 * CreateDialogParamA / CreateDialogIndirectParamA /
 * EndDialog。この層には資源が無いので、テンプレートは
 * メモリ上の DLGTEMPLATE へのポインタで渡す (Param 系
 * も間接形式と同じ扱い。資源名・ID が来たら失敗する)。
 * 古典形式と、段階 14 で DLGTEMPLATEEX (dlgVer 1 +
 * 署名 0xFFFF) の両方を読む。項目はホスト実装
 * コントロール (BUTTON / EDIT / STATIC / LISTBOX /
 * SCROLLBAR / COMBOBOX) だけが使え、登録クラスの
 * 項目や資源メニューは失敗を返す。EX 固有の
 * helpID / exStyle は段階 15 で窓へ保持し、取得 API
 * で読み戻せる (WS_EX_TRANSPARENT の反映を含む。
 * それ以外のビットは保持と取得だけ。pe.h に明記)。
 *
 * モーダルの配送: DialogBox は WM_INITDIALOG を
 * PE_CALL_DIALOG 枠で届けてから PE_GUI_Y_DIALOGBOX
 * 待ちに入る。待ちの間に届いた通知 (キューにある
 * ダイアログ宛メッセージと、ダイアログ所有の
 * タイマー) は pe_gui_dialog_take が拾って
 * CALL_AGAIN で DlgProc へ届ける。EndDialog が
 * 立ったら、DlgProc の戻り際に枠を畳んで
 * PE_GUI_Y_RET で DialogBox の戻り値を確定する。
 * ================================================================ */

static int dlg_by_win(int slot) {
    for (int i = 0; i < PE_DLG_MAX; i++) {
        if (g_dlgs[i].used && g_dlgs[i].win == slot) {
            return i;
        }
    }
    return -1;
}

static int dlg_by_hwnd(uint64_t hwnd) {
    int wi = win_index(hwnd);
    return (wi >= 0) ? dlg_by_win(wi) : -1;
}

/* ダイアログ窓が win_free で消えたときの後始末。
 * モーダルは「終わった」印だけ付け (畳むのは
 * DlgProc の戻り際)、モードレスは登録を外す。 */
static void dlg_on_win_free(int slot) {
    int di = dlg_by_win(slot);
    if (di < 0) {
        return;
    }
    if (g_dlgs[di].modal) {
        if (!g_dlgs[di].ended) {
            g_dlgs[di].ended = 1;
            g_dlgs[di].result = 0;
        }
    } else {
        g_dlgs[di].used = 0;
    }
}

/* 最初にフォーカスする子 (作成順 = スロット昇順)。
 * 見えて有効なコントロールが無ければダイアログ
 * 自身を返す。 */
static int dlg_first_focus(int dlg_slot) {
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *w = &g_windows[i];
        if (w->used && w->parent == dlg_slot &&
            w->ctrl != PE_CTRL_NONE && w->visible &&
            w->enabled) {
            return i;
        }
    }
    return dlg_slot;
}

/* ダイアログの背景と子コントロールを描く。背景は
 * ホストの持ち物なので、遮蔽クリップ (ゲスト描画が
 * コントロールを塗り潰さないための仕組み) を通さず
 * フックへ直接出す — 子はこの直後に描き直される。
 * ただし手前に別のトップレベル窓が重なっている
 * ときは、そちらを塗らないようクリップ側へ倒す。 */
static void dlg_paint(int slot) {
    pe_window *w = &g_windows[slot];
    if (!w->used || !w->visible) {
        return;
    }
    const compat_ext_io *e = gui_ext();
    int clipped = 0;
    int myz = z_pos_of(slot);
    for (int i = 0; i < PE_MAX_WINDOWS && !clipped; i++) {
        pe_window *o = &g_windows[i];
        if (i == slot || !o->used || !o->visible ||
            o->parent >= 0) {
            continue;
        }
        if (z_pos_of(i) > myz &&
            o->x < w->x + (int32_t)w->w &&
            o->x + (int32_t)o->w > w->x &&
            o->y < w->y + (int32_t)w->h &&
            o->y + (int32_t)o->h > w->y) {
            clipped = 1;
        }
    }
    if (clipped) {
        gui_fill(w, 0, 0, w->w, w->h, PE_DLG_FACE);
    } else if (e != NULL && e->fb_fill != NULL) {
        e->fb_fill((uint32_t)w->x, (uint32_t)w->y, w->w,
                   w->h, PE_DLG_FACE);
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].parent == slot) {
            ctrl_paint_slot(i);
        }
    }
    if (e != NULL && e->fb_flush != NULL) {
        e->fb_flush();
    }
}

/* ダイアログを畳む: 登録を外し、窓 (と子) を消す。 */
static void dlg_close(int di) {
    pe_dialog *d = &g_dlgs[di];
    int wi = d->win;
    d->used = 0;
    d->ended = 1;
    for (int i = 0; i < g_dlg_mlen; i++) {
        if (g_dlg_mstack[i] == di) {
            for (int k = i + 1; k < g_dlg_mlen; k++) {
                g_dlg_mstack[k - 1] = g_dlg_mstack[k];
            }
            g_dlg_mlen--;
            break;
        }
    }
    if (wi >= 0 && g_windows[wi].used) {
        win_free(wi);
    }
}

/* ---- テンプレートの読み取り (範囲検査つき) ---- */

static int dlg_rd16(uint64_t base, size_t off, uint16_t *out) {
    if (off > (size_t)PE_DLG_TMPL_MAX - 2 ||
        !compat_ptr_ok(base + off, 2)) {
        return -1;
    }
    const uint8_t *p =
        (const uint8_t *)(uintptr_t)(base + off);
    *out = (uint16_t)(p[0] | (p[1] << 8));
    return 0;
}

static int dlg_rd32(uint64_t base, size_t off, uint32_t *out) {
    uint16_t lo, hi;
    if (dlg_rd16(base, off, &lo) != 0 ||
        dlg_rd16(base, off + 2, &hi) != 0) {
        return -1;
    }
    *out = (uint32_t)lo | ((uint32_t)hi << 16);
    return 0;
}

/* UTF-16LE の文字列を読む。ASCII の範囲外は '?' に
 * 置き換える (この層の描画は 1 バイト文字だけ)。
 * cap 以上の長さは失敗とする。 */
static int dlg_rd_u16str(uint64_t base, size_t *poff,
                         char *out, size_t cap) {
    size_t off = *poff;
    size_t n = 0;
    for (;;) {
        uint16_t wc;
        if (dlg_rd16(base, off, &wc) != 0) {
            return -1;
        }
        off += 2;
        if (wc == 0) {
            break;
        }
        if (n + 1 >= cap) {
            return -1;
        }
        out[n++] = (wc < 0x80) ? (char)wc : '?';
    }
    out[n] = '\0';
    *poff = off;
    return 0;
}

typedef struct {
    int ctrl;
    uint32_t style;
    int x, y, cx, cy;
    /* ID は古典形式では WORD、EX では DWORD。
     * id_ex が真なら DWORD のまま解釈する。 */
    uint32_t id;
    int id_ex;
    /* EX の helpID / exStyle (段階 15): 窓へ保持し、
     * GetWindowContextHelpId / GetWindowLongA で
     * 取得できる。古典形式では 0。 */
    uint32_t help_id;
    uint32_t ex_style;
    char title[128];
} pe_dlg_item;

typedef struct {
    uint32_t style;
    int x, y, cx, cy;
    char title[128];
    int font_px;
    int n_items;
    /* EX の helpID / exStyle (段階 15、項目と同じ)。 */
    uint32_t help_id;
    uint32_t ex_style;
    pe_dlg_item items[PE_DLG_MAX_ITEMS];
} pe_dlg_template;

/* 解析の作業領域。解析と作成は yield を挟まずに
 * 終わるので、共有の 1 つで足りる。 */
static pe_dlg_template g_dlg_tmpl;

/* DLGTEMPLATE / DLGTEMPLATEEX を解析する。
 * 0 = 成功、-1 = 失敗 (形式不正・未対応要素・
 * 範囲外)。EX (段階 14) は dlgVer 1 + 署名 0xFFFF
 * で始まり、helpID / exStyle の分だけ古典形式より
 * 前置きが長い。EX 固有の helpID / exStyle (本体と
 * 項目の両方) は段階 15 で窓へ保持し、取得 API で
 * 読み戻せるようにした (WS_EX_TRANSPARENT の当たり
 * 判定への反映を含む)。それ以外の拡張スタイルの
 * ビットにはこの層に対応する仕組みが無いため、
 * 保持と取得だけを行い描画・動作へは反映しない
 * (黙って捨てず pe.h に明記する)。 */
static int dlg_parse(uint64_t tmpl, pe_dlg_template *out) {
    memset(out, 0, sizeof(*out));
    out->font_px = 16;
    uint16_t w0, w1;
    if (dlg_rd16(tmpl, 0, &w0) != 0 ||
        dlg_rd16(tmpl, 2, &w1) != 0) {
        return -1;
    }
    int ex = (w0 == 0x0001 && w1 == 0xFFFF);
    uint32_t style;
    uint16_t cdit, xs, ys, cxs, cys;
    size_t off;
    if (ex) {
        /* DLGTEMPLATEEX: helpID +4、exStyle +8、
         * style +12、cDlgItems +16、x/y/cx/cy は
         * +18 から。 */
        uint32_t help_id, ex_style;
        if (dlg_rd32(tmpl, 4, &help_id) != 0 ||
            dlg_rd32(tmpl, 8, &ex_style) != 0 ||
            dlg_rd32(tmpl, 12, &style) != 0 ||
            dlg_rd16(tmpl, 16, &cdit) != 0 ||
            dlg_rd16(tmpl, 18, &xs) != 0 ||
            dlg_rd16(tmpl, 20, &ys) != 0 ||
            dlg_rd16(tmpl, 22, &cxs) != 0 ||
            dlg_rd16(tmpl, 24, &cys) != 0) {
            return -1;
        }
        out->help_id = help_id;
        out->ex_style = ex_style;
        off = 26;
    } else {
        if (dlg_rd32(tmpl, 0, &style) != 0 ||
            dlg_rd16(tmpl, 8, &cdit) != 0 ||
            dlg_rd16(tmpl, 10, &xs) != 0 ||
            dlg_rd16(tmpl, 12, &ys) != 0 ||
            dlg_rd16(tmpl, 14, &cxs) != 0 ||
            dlg_rd16(tmpl, 16, &cys) != 0) {
            return -1;
        }
        off = 18;
    }
    if (cdit > PE_DLG_MAX_ITEMS) {
        return -1;
    }
    out->style = style;
    out->x = (int16_t)xs;
    out->y = (int16_t)ys;
    out->cx = (int16_t)cxs;
    out->cy = (int16_t)cys;
    /* メニュー: 無し (0) だけを受ける。資源への参照
     * (序数・名前) はこの層では解決できない。 */
    uint16_t mw;
    if (dlg_rd16(tmpl, off, &mw) != 0) {
        return -1;
    }
    if (mw != 0) {
        return -1;
    }
    off += 2;
    /* クラス: 無し (標準)、標準ダイアログクラスの
     * アトム (0x8002)、登録済みクラスの名前か
     * アトム (中身は DlgProc が司るので受け取る
     * だけ) なら受ける。 */
    uint16_t cw;
    if (dlg_rd16(tmpl, off, &cw) != 0) {
        return -1;
    }
    if (cw == 0) {
        off += 2;
    } else if (cw == 0xFFFF) {
        uint16_t atom;
        if (dlg_rd16(tmpl, off + 2, &atom) != 0) {
            return -1;
        }
        off += 4;
        if (atom != 0x8002 &&
            !(atom >= PE_ATOM_BASE &&
              atom < PE_ATOM_BASE + PE_MAX_CLASSES &&
              g_classes[atom - PE_ATOM_BASE].used)) {
            return -1;
        }
    } else {
        char cname[32];
        if (dlg_rd_u16str(tmpl, &off, cname,
                          sizeof(cname)) != 0 ||
            class_find(cname) < 0) {
            return -1;
        }
    }
    /* タイトル。 */
    if (dlg_rd_u16str(tmpl, &off, out->title,
                      sizeof(out->title)) != 0) {
        return -1;
    }
    /* フォント (DS_SETFONT / DS_SHELLFONT のとき):
     * ポイント数と書体名。書体は内蔵 1 書体だけ
     * なので読み捨て、大きさだけを単位換算に使う。
     * EX のフォントブロック (段階 14) はポイント数
     * の後に太さ・斜体・文字集合が入る。ダイアログの
     * 文字はホストのビットマップ描画で装飾の概念が
     * 無いため、それらは読み取るだけで反映しない
     * (pe.h に明記)。 */
    if ((style & DS_SETFONT) != 0) {
        uint16_t pts;
        if (dlg_rd16(tmpl, off, &pts) != 0) {
            return -1;
        }
        off += 2;
        if (ex) {
            uint16_t weight;
            uint16_t tail;
            if (dlg_rd16(tmpl, off, &weight) != 0 ||
                dlg_rd16(tmpl, off + 2, &tail) != 0) {
                return -1;
            }
            (void)weight;
            (void)tail; /* 斜体バイト + 文字集合 */
            off += 4;
        }
        char fname[64];
        if (dlg_rd_u16str(tmpl, &off, fname,
                          sizeof(fname)) != 0) {
            return -1;
        }
        int px = (int)pts * 2;
        if (px < 12) {
            px = 12;
        }
        if (px > 64) {
            px = 64;
        }
        out->font_px = px;
    }
    out->n_items = (int)cdit;
    for (int i = 0; i < (int)cdit; i++) {
        /* 項目はテンプレート先頭から 4 バイト境界。 */
        off = (off + 3) & ~(size_t)3;
        pe_dlg_item *it = &out->items[i];
        uint32_t istyle;
        uint16_t ix, iy, icx, icy;
        if (ex) {
            /* DLGITEMTEMPLATEEX (段階 14): helpID +0、
             * exStyle +4、style +8、座標 +12 から、
             * id は DWORD で +20。helpID / exStyle は
             * 段階 15 で窓へ保持する (本体と同じ)。 */
            uint32_t ihelp, iexstyle, iid32;
            if (dlg_rd32(tmpl, off, &ihelp) != 0 ||
                dlg_rd32(tmpl, off + 4, &iexstyle) != 0 ||
                dlg_rd32(tmpl, off + 8, &istyle) != 0 ||
                dlg_rd16(tmpl, off + 12, &ix) != 0 ||
                dlg_rd16(tmpl, off + 14, &iy) != 0 ||
                dlg_rd16(tmpl, off + 16, &icx) != 0 ||
                dlg_rd16(tmpl, off + 18, &icy) != 0 ||
                dlg_rd32(tmpl, off + 20, &iid32) != 0) {
                return -1;
            }
            it->help_id = ihelp;
            it->ex_style = iexstyle;
            it->id = iid32;
            it->id_ex = 1;
            off += 24;
        } else {
            uint16_t iid;
            if (dlg_rd32(tmpl, off, &istyle) != 0 ||
                dlg_rd16(tmpl, off + 8, &ix) != 0 ||
                dlg_rd16(tmpl, off + 10, &iy) != 0 ||
                dlg_rd16(tmpl, off + 12, &icx) != 0 ||
                dlg_rd16(tmpl, off + 14, &icy) != 0 ||
                dlg_rd16(tmpl, off + 16, &iid) != 0) {
                return -1;
            }
            it->id = iid;
            it->id_ex = 0;
            off += 18;
        }
        it->style = istyle;
        it->x = (int16_t)ix;
        it->y = (int16_t)iy;
        it->cx = (int16_t)icx;
        it->cy = (int16_t)icy;
        /* 項目のクラス: 定義アトム (0xFFFF + 番号)
         * か、標準コントロールの名前だけを受ける。
         * 登録クラスは失敗を返す。 */
        uint16_t iw;
        if (dlg_rd16(tmpl, off, &iw) != 0) {
            return -1;
        }
        if (iw == 0xFFFF) {
            uint16_t atom;
            if (dlg_rd16(tmpl, off + 2, &atom) != 0) {
                return -1;
            }
            off += 4;
            switch (atom) {
            case 0x80: it->ctrl = PE_CTRL_BUTTON; break;
            case 0x81: it->ctrl = PE_CTRL_EDIT; break;
            case 0x82: it->ctrl = PE_CTRL_STATIC; break;
            case 0x83: it->ctrl = PE_CTRL_LISTBOX; break;
            case 0x84: it->ctrl = PE_CTRL_SCROLLBAR; break;
            case 0x85: it->ctrl = PE_CTRL_COMBOBOX; break;
            default: return -1;
            }
        } else {
            char cname[32];
            if (dlg_rd_u16str(tmpl, &off, cname,
                              sizeof(cname)) != 0) {
                return -1;
            }
            it->ctrl = sys_class_kind(cname);
            if (it->ctrl == PE_CTRL_NONE) {
                return -1;
            }
        }
        /* 項目のタイトル: 資源への参照 (0xFFFF +
         * 序数) は空として扱う。 */
        uint16_t tw;
        if (dlg_rd16(tmpl, off, &tw) != 0) {
            return -1;
        }
        if (tw == 0xFFFF) {
            uint16_t ord;
            if (dlg_rd16(tmpl, off + 2, &ord) != 0) {
                return -1;
            }
            off += 4;
            it->title[0] = '\0';
        } else if (dlg_rd_u16str(tmpl, &off, it->title,
                                 sizeof(it->title)) != 0) {
            return -1;
        }
        /* 作成時データ (長さ + バイト列) は読み捨てる。 */
        uint16_t extra;
        if (dlg_rd16(tmpl, off, &extra) != 0) {
            return -1;
        }
        off += 2 + (size_t)extra;
        if (off > (size_t)PE_DLG_TMPL_MAX) {
            return -1;
        }
    }
    return 0;
}

/* 子コントロール 1 つを作る (CreateWindow の子窓と
 * 同じ規則で、ダイアログの内側に切り取る)。 */
static int dlg_create_child(int dlg_slot,
                            const pe_dlg_item *it,
                            int32_t dx, int32_t dy,
                            int32_t dw, int32_t dh,
                            int ux, int uy) {
    int slot = -1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (!g_windows[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -1;
    }
    int32_t ax = dx + it->x * ux;
    int32_t ay = dy + it->y * uy;
    int32_t aw = it->cx * ux;
    int32_t ah = it->cy * uy;
    if (aw < 1) {
        aw = 1;
    }
    if (ah < 1) {
        ah = 1;
    }
    if (ax >= dx + dw || ay >= dy + dh) {
        return -1; /* ダイアログの完全に外は失敗 */
    }
    if (ax + aw > dx + dw) {
        aw = dx + dw - ax;
    }
    if (ay + ah > dy + dh) {
        ah = dy + dh - ay;
    }
    if (aw < 1 || ah < 1) {
        return -1;
    }
    pe_window *w = &g_windows[slot];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->menu = -1;
    w->lb_sel = -1;
    w->cls = -1;
    w->parent = dlg_slot;
    w->ctrl = it->ctrl;
    /* ID: 古典形式は WORD なので -1 (0xFFFF) を符号
     * 拡張して持つ (GetDlgItem の引数と突き合わせる
     * ため)。EX は DWORD のまま符号拡張する
     * (段階 14)。 */
    w->ctrl_id = it->id_ex
                     ? (uint64_t)(int64_t)(int32_t)it->id
                     : (uint64_t)(int64_t)(int16_t)it->id;
    w->style = it->style;
    w->ex_style = it->ex_style; /* 段階 15 */
    w->help_id = it->help_id;   /* 段階 15 */
    w->x = ax;
    w->y = ay;
    w->w = (uint32_t)aw;
    w->h = (uint32_t)ah;
    w->visible = (it->style & WS_VISIBLE) != 0;
    w->enabled = ((it->style & WS_DISABLED) == 0);
    if (it->ctrl == PE_CTRL_SCROLLBAR) {
        w->sb_min = 0;
        w->sb_max = 100;
        w->sb_pos = 0;
        w->sb_page = 0;
    }
    if (it->ctrl == PE_CTRL_EDIT) {
        w->ed_limit = PE_EDIT_DEFAULT_LIMIT;
        w->ed_readonly = ((it->style & ES_READONLY) != 0);
        w->ed_pw = ((it->style & ES_PASSWORD) != 0) ? '*' : 0;
    }
    if (it->ctrl == PE_CTRL_COMBOBOX) {
        /* 種別の検査だけ (CreateWindow と同じ規則)。
         * オーナードローは段階 16 で全種別・FIXED /
         * VARIABLE とも対応した。 */
        uint32_t kind = it->style & 3u;
        if (kind != CBS_SIMPLE && kind != CBS_DROPDOWN &&
            kind != CBS_DROPDOWNLIST) {
            return -1;
        }
        w->ed_limit = PE_EDIT_DEFAULT_LIMIT;
    }
    if (it->ctrl == PE_CTRL_LISTBOX ||
        it->ctrl == PE_CTRL_COMBOBOX) {
        w->lb_item_h = PE_LB_ROW_H;
        w->lb_caret = -1;
        if (win_is_owner_draw(w)) {
            /* 測定構造体を用意しておく (配送は
             * dlg_create の後の初期化列で行う)。 */
            od_measure_alloc(w);
        }
    }
    w->dirty = 1;
    w->seq = ++g_win_seq;
    win_set_text(w, it->title);
    w->text_color = 0x000000;
    w->bk_color = 0xFFFFFF;
    w->pen = PE_STOCK_BASE + 7;
    w->brush = PE_STOCK_BASE + 0;
    return slot;
}

/* テンプレートからダイアログ窓と子を作り、登録する。
 * 成功したら窓スロット、失敗したら -1 (作りかけは
 * 畳む)。登録の添字は out_di へ返す。 */
static int dlg_create(const pe_dlg_template *t,
                      uint64_t proc, int modal, int *out_di) {
    int di = -1;
    for (int i = 0; i < PE_DLG_MAX; i++) {
        if (!g_dlgs[i].used) {
            di = i;
            break;
        }
    }
    if (di < 0) {
        return -1;
    }
    /* ダイアログ単位 → ピクセル: フォント高さ F
     * (DS_SETFONT のポイント数 x2、無ければ 16) に
     * 対し、横は F/6、縦は F/8 を 1 単位とする。 */
    int ux = t->font_px / 6;
    int uy = t->font_px / 8;
    if (ux < 1) {
        ux = 1;
    }
    if (uy < 1) {
        uy = 1;
    }
    int32_t dx = t->x * ux, dy = t->y * uy;
    int32_t dw = t->cx * ux, dh = t->cy * uy;
    if (dx < 0) {
        dx = 0;
    }
    if (dy < 0) {
        dy = 0;
    }
    if (dw < 1) {
        dw = 1;
    }
    if (dh < 1) {
        dh = 1;
    }
    if (dx >= COMPAT_FB_WIDTH || dy >= COMPAT_FB_HEIGHT) {
        return -1;
    }
    if (dx + dw > COMPAT_FB_WIDTH) {
        dw = COMPAT_FB_WIDTH - dx;
    }
    if (dy + dh > COMPAT_FB_HEIGHT) {
        dh = COMPAT_FB_HEIGHT - dy;
    }
    int slot = -1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (!g_windows[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        return -1;
    }
    pe_window *w = &g_windows[slot];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->menu = -1;
    w->lb_sel = -1;
    w->cls = -1;
    w->parent = -1;
    w->ctrl = PE_CTRL_NONE;
    w->is_dlg = 1;
    w->wndproc = proc;
    w->style = t->style;
    w->ex_style = t->ex_style; /* 段階 15 */
    w->help_id = t->help_id;   /* 段階 15 */
    w->x = dx;
    w->y = dy;
    w->w = (uint32_t)dw;
    w->h = (uint32_t)dh;
    /* モーダルは常に見える。モードレスは
     * テンプレートの WS_VISIBLE に従う。 */
    w->visible = modal ? 1 : ((t->style & WS_VISIBLE) != 0);
    w->enabled = ((t->style & WS_DISABLED) == 0);
    w->dirty = 1;
    w->seq = ++g_win_seq;
    z_add_front(slot);
    win_set_text(w, t->title);
    w->text_color = 0x000000;
    w->bk_color = 0xFFFFFF;
    w->pen = PE_STOCK_BASE + 7;
    w->brush = PE_STOCK_BASE + 0;
    /* 子を作る前に登録する (失敗時の後始末と、
     * win_free からの通知のため)。 */
    g_dlgs[di].used = 1;
    g_dlgs[di].win = slot;
    g_dlgs[di].proc = proc;
    g_dlgs[di].modal = modal;
    g_dlgs[di].started = 0;
    g_dlgs[di].ended = 0;
    g_dlgs[di].result = 0;
    g_dlgs[di].defid = 0;
    g_dlgs[di].defid_set = 0;
    g_dlgs[di].measure_len = 0;
    g_dlgs[di].measure_pos = 0;
    g_dlgs[di].init_wp = 0;
    g_dlgs[di].init_lp = 0;
    if (modal) {
        g_dlg_mstack[g_dlg_mlen++] = di;
    }
    for (int i = 0; i < t->n_items; i++) {
        if (dlg_create_child(slot, &t->items[i], dx, dy,
                             dw, dh, ux, uy) < 0) {
            dlg_close(di);
            return -1;
        }
    }
    /* オーナードローの子の測定列 (段階 14): 子の
     * スロットは作成順 = テンプレート順に昇順なの
     * で、そのまま走査すれば順序が保たれる。測定
     * 構造体を用意できた子だけが対象。可変高の子
     * (段階 16) は作成時点で項目が無いので対象外
     * (項目ごとの測定は追加のたびに届く)。 */
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        pe_window *cw = &g_windows[i];
        if (cw->used && cw->parent == slot &&
            win_is_owner_draw(cw) &&
            !lb_is_variable(cw) &&
            cw->od_measure_ptr != 0 &&
            g_dlgs[di].measure_len < PE_DLG_MAX_ITEMS) {
            g_dlgs[di]
                .measure_slots[g_dlgs[di].measure_len++] = i;
        }
    }
    if (w->visible) {
        g_active_win = slot;
        gui_set_focus(dlg_first_focus(slot));
        dlg_paint(slot);
        w->dirty = 0;
    }
    *out_di = di;
    return slot;
}

/* ダイアログの初期化列を 1 段進める (段階 14):
 * 測定義務のある子が残っていれば WM_MEASUREITEM
 * (stage 1 の枠)、無ければ WM_INITDIALOG を積む。
 * 最初の呼び出しは DialogBox / CreateDialog の
 * 文脈から (yield は PE_GUI_Y_CALL)、続きは
 * pe_wndproc_returned から (CALL_AGAIN に直すのは
 * 呼び出し側)。積んだら 1。 */
static int dlg_push_init_step(int di) {
    pe_dialog *d = &g_dlgs[di];
    int wi = d->win;
    if (wi < 0 || !g_windows[wi].used) {
        return 0;
    }
    int api = d->modal ? PE_CALL_DIALOG : PE_CALL_DLGINIT;
    if (d->measure_pos < d->measure_len) {
        int child = d->measure_slots[d->measure_pos];
        pe_window *cw = &g_windows[child];
        if (od_measure_fill(cw) != 0) {
            /* 構造体を置けない: この子の測定は諦め
             * (既定の行高のまま)、次へ進む。 */
            d->measure_pos++;
            return dlg_push_init_step(di);
        }
        if (call_push(api, d->proc, win_hwnd(wi),
                      WM_MEASUREITEM, cw->ctrl_id,
                      cw->od_measure_ptr,
                      (uint64_t)child) != 0) {
            return 0;
        }
        g_calls[g_call_len - 1].stage = 1;
        return 1;
    }
    d->started = 1;
    uint64_t preset = d->modal ? 0 : win_hwnd(wi);
    if (call_push(api, d->proc, win_hwnd(wi),
                  WM_INITDIALOG, d->init_wp, d->init_lp,
                  preset) != 0) {
        return 0;
    }
    return 1;
}

/* キューの中から宛先のメッセージを 1 つ取り出す
 * (順序は保つ)。 */
static int queue_take_for(uint64_t hwnd, pe_msg *out) {
    for (int i = 0; i < g_q_len; i++) {
        int idx = (g_q_head + i) % PE_MSGQ_LEN;
        if (g_queue[idx].hwnd == hwnd) {
            *out = g_queue[idx];
            for (int k = i; k + 1 < g_q_len; k++) {
                g_queue[(g_q_head + k) % PE_MSGQ_LEN] =
                    g_queue[(g_q_head + k + 1) %
                            PE_MSGQ_LEN];
            }
            g_q_len--;
            return 1;
        }
    }
    return 0;
}

/* モーダルダイアログへ届けられるメッセージ (キュー
 * の通知・投稿と、ダイアログ所有のタイマー) が
 * あれば、DlgProc 呼び出し枠を積んで CALL_AGAIN に
 * する。届けたら 1。 */
static int dlg_try_deliver(int di) {
    pe_dialog *d = &g_dlgs[di];
    int wi = d->win;
    if (wi < 0 || !g_windows[wi].used) {
        return 0;
    }
    /* 項目の測定待ち (段階 16): このダイアログの
     * 系統に可変高項目の測定待ちがあれば、描画より
     * 先に届ける (高さが決まらないと描けない)。 */
    if (!g_cm_active &&
        od_measure_start_next_sub(0, OD_CTX_DIALOGBOX,
                                  wi)) {
        g_yield = PE_GUI_Y_CALL_AGAIN;
        return 1;
    }
    /* オーナードローの描画待ち (段階 14): この
     * ダイアログの系統に描画待ちがあれば、キューの
     * 通知より先に WM_DRAWITEM の連鎖を届ける。
     * 連鎖が終わるとモーダル待ちへ戻る。系統の外の
     * 作業はここでは触らない (API の境界で届く)。 */
    {
        int slot, idx;
        uint32_t act;
        if (od_find_work(&slot, &idx, &act, wi) &&
            od_start_next_sub(0, OD_CTX_DIALOGBOX, wi)) {
            g_yield = PE_GUI_Y_CALL_AGAIN;
            return 1;
        }
    }
    /* メニューのオーナードロー描画待ち (段階 15):
     * ダイアログが所有するポップアップや、ダイアログ
     * 自身のバー項目の描画待ちもここで届ける。 */
    if (menu_od_start_next_sub(0, OD_CTX_DIALOGBOX, wi)) {
        g_yield = PE_GUI_Y_CALL_AGAIN;
        return 1;
    }
    pe_msg m;
    int have = queue_take_for(win_hwnd(wi), &m);
    if (!have && g_pe_io.tick_ms != NULL) {
        uint32_t now = pe_now();
        for (int i = 0; i < PE_MAX_TIMERS; i++) {
            pe_timer *t = &g_timers[i];
            if (!t->used || t->win != wi ||
                (int32_t)(now - t->next) < 0) {
                continue;
            }
            memset(&m, 0, sizeof(m));
            m.hwnd = win_hwnd(wi);
            m.msg = WM_TIMER;
            m.wp = t->id;
            m.lp = t->proc;
            t->next = now + t->elapse;
            have = 1;
            break;
        }
    }
    if (!have) {
        return 0;
    }
    if (call_push(PE_CALL_DIALOG, d->proc, m.hwnd, m.msg,
                  m.wp, m.lp, 0) != 0) {
        return 0;
    }
    /* ランナー側の枠は最初の CALL で積んである。
     * 以後の配送は積み直さない (CALL_AGAIN)。 */
    g_yield = PE_GUI_Y_CALL_AGAIN;
    return 1;
}

/* モーダル待ちの取り出し (ランナー文脈)。ダイアログ
 * が終わっていれば結果を返して 1、DlgProc 呼び出し
 * が必要になれば yield を CALL_AGAIN に変えて 0、
 * それ以外は 0。 */
int pe_gui_dialog_take(uint64_t *result) {
    if (g_dlg_mlen <= 0) {
        return 0;
    }
    int di = g_dlg_mstack[g_dlg_mlen - 1];
    if (di < 0 || !g_dlgs[di].used) {
        return 0;
    }
    pe_dialog *d = &g_dlgs[di];
    int wi = d->win;
    if (d->ended || wi < 0 || !g_windows[wi].used) {
        int64_t res = d->ended ? d->result : 0;
        dlg_close(di);
        *result = (uint64_t)res;
        return 1;
    }
    if (g_quit_set) {
        /* 終了通知は外側のループのために残し、
         * ダイアログだけを終わらせる。 */
        dlg_close(di);
        *result = 0;
        return 1;
    }
    if (g_windows[wi].dirty) {
        g_windows[wi].dirty = 0;
        dlg_paint(wi);
    }
    if (dlg_try_deliver(di)) {
        return 0;
    }
    return 0;
}

/* DialogBox 系の共通処理 (モーダル)。 */
static int64_t win_dialog_box(compat_regs *r) {
    uint64_t tmpl = r->rdx;
    uint64_t proc = r->r9;
    if (tmpl < 0x10000) {
        /* 資源名・ID が来た: この層に資源は無い。 */
        g_last_error = 1813; /* ERROR_RESOURCE_NOT_FOUND */
        return -1;
    }
    if (proc == 0 || g_dlg_mlen >= PE_DLG_MAX) {
        g_last_error = 87;
        return -1;
    }
    if (dlg_parse(tmpl, &g_dlg_tmpl) != 0) {
        g_last_error = 87;
        return -1;
    }
    int di = -1;
    int slot = dlg_create(&g_dlg_tmpl, proc, 1, &di);
    if (slot < 0) {
        g_last_error = 87;
        return -1;
    }
    /* 初期化列 (段階 14): オーナードローの子が
     * いれば WM_MEASUREITEM を先に届け、最後に
     * WM_INITDIALOG (wParam は最初にフォーカスする
     * 子のハンドル、lParam は初期化パラメータ)。 */
    int f = dlg_first_focus(slot);
    g_dlgs[di].init_wp = win_hwnd(f);
    g_dlgs[di].init_lp = stack_arg(r, 5);
    if (!dlg_push_init_step(di)) {
        dlg_close(di);
        g_last_error = 87;
        return -1;
    }
    return 0; /* yield 中: 結果は EndDialog の値 */
}

/* CreateDialog 系の共通処理 (モードレス)。
 * WM_INITDIALOG を届けてから hwnd を返す。 */
static int64_t win_create_dialog(compat_regs *r) {
    uint64_t tmpl = r->rdx;
    uint64_t proc = r->r9;
    if (tmpl < 0x10000) {
        g_last_error = 1813;
        return 0;
    }
    if (proc == 0) {
        g_last_error = 87;
        return 0;
    }
    if (dlg_parse(tmpl, &g_dlg_tmpl) != 0) {
        g_last_error = 87;
        return 0;
    }
    int di = -1;
    int slot = dlg_create(&g_dlg_tmpl, proc, 0, &di);
    if (slot < 0) {
        g_last_error = 87;
        return 0;
    }
    int f = dlg_first_focus(slot);
    g_dlgs[di].init_wp = win_hwnd(f);
    g_dlgs[di].init_lp = stack_arg(r, 5);
    if (!dlg_push_init_step(di)) {
        dlg_close(di);
        g_last_error = 87;
        return 0;
    }
    return 0; /* yield 中: final が hwnd (壊れたら 0) */
}

/* EndDialog: 最も内側のモーダルダイアログだけを
 * 終わらせる。実際の破棄は DlgProc の戻り際 (待ち中
 * なら取り出しの際) に行う。モードレスへの呼び出し
 * は失敗を返す (そちらは DestroyWindow で閉じる)。 */
static int64_t win_end_dialog(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    int di = dlg_by_win(wi);
    if (di < 0 || !g_dlgs[di].modal || g_dlg_mlen <= 0 ||
        g_dlg_mstack[g_dlg_mlen - 1] != di) {
        g_last_error = 87;
        return 0;
    }
    g_dlgs[di].ended = 1;
    g_dlgs[di].result = (int64_t)r->rdx;
    return 1;
}

/* ---- GDI オブジェクト ---- */

/* ストックオブジェクト: WHITE_BRUSH 0 / BLACK_BRUSH 1 /
 * LTGRAY_BRUSH 2 / DKGRAY_BRUSH 3 / NULL_BRUSH 5 /
 * WHITE_PEN 6 / BLACK_PEN 7 / NULL_PEN 8 /
 * DEFAULT_GUI_FONT 17 (段階 6: 16px 通常太さ)。 */
static int stock_resolve(uint64_t h, int *kind, uint32_t *color,
                         uint32_t *width) {
    if (h < PE_STOCK_BASE || h >= PE_STOCK_BASE + 18) {
        return -1;
    }
    switch ((unsigned)(h - PE_STOCK_BASE)) {
    case 0: *kind = 2; *color = 0xFFFFFF; break;
    case 1: *kind = 2; *color = 0x000000; break;
    case 2: *kind = 2; *color = 0xC0C0C0; break;
    case 3: *kind = 2; *color = 0x808080; break;
    case 5: *kind = 2; *color = PE_COLOR_NONE; break;
    case 6: *kind = 1; *color = 0xFFFFFF; break;
    case 7: *kind = 1; *color = 0x000000; break;
    case 8: *kind = 1; *color = PE_COLOR_NONE; break;
    case 17: *kind = 3; *color = 0; *width = 16; return 0;
    default: return -1;
    }
    *width = 1;
    return 0;
}

/* フォントの解決 (段階 6、段階 12 で装飾も返す)。
 * 成功したら px (em サイズ) と bold と装飾
 * (underline / strike) を返す。 */
static int font_resolve(uint64_t h, int32_t *px, int *bold,
                        int *underline, int *strike,
                        int *italic) {
    if (h == PE_STOCK_BASE + 17) {
        *px = 16;
        *bold = 0;
        *underline = 0;
        *strike = 0;
        *italic = 0;
        return 0;
    }
    if (h < PE_OBJ_BASE ||
        h >= PE_OBJ_BASE + PE_MAX_GOBJECTS) {
        return -1;
    }
    pe_gobj *o = &g_gobjs[h - PE_OBJ_BASE];
    if (!o->used || o->kind != 3) {
        return -1;
    }
    *px = o->px;
    *bold = o->bold;
    *underline = o->underline;
    *strike = o->strike;
    *italic = o->italic;
    return 0;
}

/* フォントを作る (段階 6)。高さは em サイズとして扱い、
 * 描画側の実サイズ 12..64px に収める。太さ 600 以上で
 * 太字マスター。書体名は受けるが、描画に使える書体は
 * 内蔵 AA フォント 1 書体だけ (pe.h の注記参照)。
 * 下線と取消線は段階 12 で描画に反映する。斜体は
 * 段階 14 で AA 描画パスの合成斜体として反映する。 */
static uint64_t font_create(int32_t height, int32_t weight,
                            int underline, int strike,
                            int italic) {
    int32_t px;
    if (height == 0) {
        px = 16;
    } else if (height < 0) {
        px = -height;
    } else {
        px = height;
    }
    if (px < 12) {
        px = 12;
    }
    if (px > 64) {
        px = 64;
    }
    for (int i = 0; i < PE_MAX_GOBJECTS; i++) {
        if (!g_gobjs[i].used) {
            g_gobjs[i].used = 1;
            g_gobjs[i].kind = 3;
            g_gobjs[i].color = 0;
            g_gobjs[i].width = 0;
            g_gobjs[i].px = px;
            g_gobjs[i].bold = (weight >= 600) ? 1 : 0;
            g_gobjs[i].underline = underline ? 1 : 0;
            g_gobjs[i].strike = strike ? 1 : 0;
            g_gobjs[i].italic = italic ? 1 : 0;
            return PE_OBJ_BASE + (uint64_t)i;
        }
    }
    return 0;
}

/* 標準カーソル (段階 6): ID → 形状番号。表に無い ID は
 * -1 (LoadCursorA が失敗を返す)。 */
static int cursor_shape_of_id(uint32_t id) {
    switch (id) {
    case 32512: return 0; /* IDC_ARROW */
    case 32513: return 1; /* IDC_IBEAM */
    case 32515: return 2; /* IDC_WAIT */
    case 32514: return 3; /* IDC_CROSS */
    default: return -1;
    }
}

static int cursor_shape_of_handle(uint64_t h) {
    if (h < PE_CURSOR_BASE || h >= PE_CURSOR_BASE + 4) {
        return -1;
    }
    return (int)(h - PE_CURSOR_BASE);
}

int pe_gui_cursor_shape(void) {
    if (g_cursor_cur == 0) {
        return 0; /* 既定は矢印 */
    }
    if (g_cursor_cur == PE_CURSOR_BASE + 0xFF) {
        return -1; /* SetCursor(NULL) で非表示 */
    }
    int s = cursor_shape_of_handle(g_cursor_cur);
    return (s >= 0) ? s : 0;
}

static int obj_resolve(uint64_t h, int *kind, uint32_t *color,
                       uint32_t *width) {
    if (stock_resolve(h, kind, color, width) == 0) {
        return 0;
    }
    if (h < PE_OBJ_BASE || h >= PE_OBJ_BASE + PE_MAX_GOBJECTS) {
        return -1;
    }
    pe_gobj *o = &g_gobjs[h - PE_OBJ_BASE];
    if (!o->used) {
        return -1;
    }
    *kind = o->kind;
    *color = o->color;
    *width = o->width;
    return 0;
}

/* HDC から窓を引く。PE_HDC_MENU はポップアップ
 * メニュー項目の描画先 (段階 15) で、窓テーブルの外の
 * 疑似窓を返す。 */
static pe_window *dc_window(uint64_t hdc) {
    if (hdc == PE_HDC_MENU) {
        return &g_menu_dc_win;
    }
    if (hdc == PE_HDC_DROP) {
        return &g_drop_dc_win;
    }
    if (hdc < PE_HDC_BASE ||
        hdc >= PE_HDC_BASE + PE_MAX_WINDOWS) {
        return NULL;
    }
    pe_window *w = &g_windows[hdc - PE_HDC_BASE];
    return w->used ? w : NULL;
}

/* 窓ポインタからスロット番号を引く。メニュー DC の
 * 疑似窓はテーブル外なので -1 (遮蔽判定では常に
 * 「遮られない」= 最前面として扱われる)。 */
static int win_slot_of(const pe_window *w) {
    if (w == &g_menu_dc_win || w == &g_drop_dc_win) {
        return -1;
    }
    return (int)(w - g_windows);
}

static uint64_t win_hdc(int i) {
    return PE_HDC_BASE + (uint64_t)i;
}

/* ---- USER32 の実装 ---- */

static int class_find(const char *name) {
    for (int i = 0; i < PE_MAX_CLASSES; i++) {
        if (!g_classes[i].used) {
            continue;
        }
        const char *a = g_classes[i].name, *b = name;
        int same = 1;
        while (*a != '\0' && *b != '\0') {
            char ca = *a, cb = *b;
            if (ca >= 'a' && ca <= 'z') {
                ca = (char)(ca - 'a' + 'A');
            }
            if (cb >= 'a' && cb <= 'z') {
                cb = (char)(cb - 'a' + 'A');
            }
            if (ca != cb) {
                same = 0;
                break;
            }
            a++;
            b++;
        }
        if (same && *a == '\0' && *b == '\0') {
            return i;
        }
    }
    return -1;
}

/* 背景ブラシのハンドルから色を引く。COLOR_*+1 の小さい
 * 値も受ける (COLOR_BACKGROUND=1 → 2、COLOR_WINDOW=5 → 6)。 */
static uint32_t brush_color_of(uint64_t h) {
    int kind;
    uint32_t color, width;
    if (obj_resolve(h, &kind, &color, &width) == 0 && kind == 2) {
        return color;
    }
    if (h >= 1 && h <= 32) {
        switch (h - 1) {
        case 5: return 0xFFFFFF;  /* COLOR_WINDOW */
        case 1: return 0x3A6EA5;  /* COLOR_BACKGROUND */
        case 15: return 0xF0F0F0; /* COLOR_BTNFACE */
        default: return 0xFFFFFF;
        }
    }
    return 0xFFFFFF;
}

static int64_t win_register_class(compat_regs *r, int ex) {
    uint64_t p = r->rcx;
    uint64_t wndproc, hbr, name_ptr;
    uint32_t style;
    if (ex) {
        /* WNDCLASSEXA (80 バイト): cbSize+0, style+4,
         * lpfn+8, hbr+48, class+64。 */
        if (!compat_ptr_ok(p, 80)) {
            g_last_error = 998;
            return 0;
        }
        const uint8_t *q = (const uint8_t *)(uintptr_t)p;
        if (*(const uint32_t *)(q + 0) != 80) {
            g_last_error = 87;
            return 0;
        }
        style = *(const uint32_t *)(q + 4);
        wndproc = *(const uint64_t *)(q + 8);
        hbr = *(const uint64_t *)(q + 48);
        name_ptr = *(const uint64_t *)(q + 64);
    } else {
        /* WNDCLASSA (72 バイト): style+0, lpfn+8,
         * hbr+48, class+64。 */
        if (!compat_ptr_ok(p, 72)) {
            g_last_error = 998;
            return 0;
        }
        const uint8_t *q = (const uint8_t *)(uintptr_t)p;
        style = *(const uint32_t *)(q + 0);
        wndproc = *(const uint64_t *)(q + 8);
        hbr = *(const uint64_t *)(q + 48);
        name_ptr = *(const uint64_t *)(q + 64);
    }
    char name[32];
    if (wndproc == 0 ||
        guest_copy_in_str(name_ptr, name, sizeof(name)) != 0) {
        g_last_error = 87;
        return 0;
    }
    if (class_find(name) >= 0) {
        g_last_error = 1410; /* ERROR_CLASS_ALREADY_EXISTS */
        return 0;
    }
    for (int i = 0; i < PE_MAX_CLASSES; i++) {
        if (g_classes[i].used) {
            continue;
        }
        pe_class *c = &g_classes[i];
        memset(c, 0, sizeof(*c));
        c->used = 1;
        size_t nl = strlen(name);
        memcpy(c->name, name, nl + 1);
        c->wndproc = wndproc;
        c->style = style;
        c->bg_color = brush_color_of(hbr);
        return (int64_t)(PE_ATOM_BASE + (uint64_t)i);
    }
    g_last_error = 87;
    return 0;
}

/* システム定義クラス (コントロール) の名前照合。
 * 大文字小文字は区別しない。 */
static int sys_class_kind(const char *name) {
    static const char *const names[6] = {
        "BUTTON", "EDIT", "STATIC", "LISTBOX", "SCROLLBAR",
        "COMBOBOX"};
    static const int kinds[6] = {PE_CTRL_BUTTON, PE_CTRL_EDIT,
                                 PE_CTRL_STATIC,
                                 PE_CTRL_LISTBOX,
                                 PE_CTRL_SCROLLBAR,
                                 PE_CTRL_COMBOBOX};
    for (int k = 0; k < 6; k++) {
        const char *a = names[k], *b = name;
        int same = 1;
        while (*a != '\0' && *b != '\0') {
            char ca = *a, cb = *b;
            if (ca >= 'a' && ca <= 'z') {
                ca = (char)(ca - 'a' + 'A');
            }
            if (cb >= 'a' && cb <= 'z') {
                cb = (char)(cb - 'a' + 'A');
            }
            if (ca != cb) {
                same = 0;
                break;
            }
            a++;
            b++;
        }
        if (same && *a == '\0' && *b == '\0') {
            return kinds[k];
        }
    }
    return PE_CTRL_NONE;
}

static int64_t win_create_window(compat_regs *r, int ex) {
    /* CreateWindowExA: (exStyle, class, name, style, x, y,
     * w, h, parent, menu, hInst, param) — 引数 5 以降は
     * スタック。CreateWindowA: (class, name, style, x, y,
     * w, h, parent, menu, hInst, param) — x までレジスタ。
     * 子窓では menu がコントロール ID になる。 */
    uint64_t class_arg, name_ptr;
    uint32_t style;
    uint32_t ex_style = 0;
    int32_t x, y, wdt, hgt;
    uint64_t parent, menu, param;
    if (ex) {
        ex_style = (uint32_t)r->rcx;
        class_arg = r->rdx;
        name_ptr = r->r8;
        style = (uint32_t)r->r9;
        x = (int32_t)(uint32_t)stack_arg(r, 5);
        y = (int32_t)(uint32_t)stack_arg(r, 6);
        wdt = (int32_t)(uint32_t)stack_arg(r, 7);
        hgt = (int32_t)(uint32_t)stack_arg(r, 8);
        parent = stack_arg(r, 9);
        menu = stack_arg(r, 10);
        param = stack_arg(r, 12);
    } else {
        class_arg = r->rcx;
        name_ptr = r->rdx;
        style = (uint32_t)r->r8;
        x = (int32_t)(uint32_t)r->r9;
        y = (int32_t)(uint32_t)stack_arg(r, 5);
        wdt = (int32_t)(uint32_t)stack_arg(r, 6);
        hgt = (int32_t)(uint32_t)stack_arg(r, 7);
        parent = stack_arg(r, 8);
        menu = stack_arg(r, 9);
        param = stack_arg(r, 11);
    }
    int parent_slot = -1;
    if (parent != 0) {
        parent_slot = win_index(parent);
        if (parent_slot < 0) {
            g_last_error = 1400; /* ERROR_INVALID_WINDOW_HANDLE */
            return 0;
        }
    }
    /* クラス解決: システム定義クラス (コントロール) か
     * 登録済みクラスか。定義クラスのアトム形式
     * (0x80 = BUTTON、0x81 = EDIT、0x82 = STATIC、
     * 0x83 = LISTBOX、0x84 = SCROLLBAR、0x85 =
     * COMBOBOX) も受ける。 */
    int ctrl = PE_CTRL_NONE;
    int cls = -1;
    if (class_arg < 0x10000) {
        uint64_t atom = class_arg;
        if (atom == 0x80) {
            ctrl = PE_CTRL_BUTTON;
        } else if (atom == 0x81) {
            ctrl = PE_CTRL_EDIT;
        } else if (atom == 0x82) {
            ctrl = PE_CTRL_STATIC;
        } else if (atom == 0x83) {
            ctrl = PE_CTRL_LISTBOX;
        } else if (atom == 0x84) {
            ctrl = PE_CTRL_SCROLLBAR;
        } else if (atom == 0x85) {
            ctrl = PE_CTRL_COMBOBOX;
        } else if (atom >= PE_ATOM_BASE &&
                   atom < PE_ATOM_BASE + PE_MAX_CLASSES &&
                   g_classes[atom - PE_ATOM_BASE].used) {
            cls = (int)(atom - PE_ATOM_BASE);
        } else {
            g_last_error = 1407; /* ERROR_CANNOT_FIND_WND_CLASS */
            return 0;
        }
    } else {
        char cname[32];
        if (guest_copy_in_str(class_arg, cname, sizeof(cname)) != 0) {
            g_last_error = 1407;
            return 0;
        }
        ctrl = sys_class_kind(cname);
        if (ctrl == PE_CTRL_NONE) {
            cls = class_find(cname);
            if (cls < 0) {
                g_last_error = 1407;
                return 0;
            }
        }
    }
    char title[128];
    title[0] = '\0';
    if (name_ptr != 0) {
        if (guest_copy_in_str(name_ptr, title, sizeof(title)) != 0) {
            g_last_error = 998;
            return 0;
        }
    }
    if (ctrl != PE_CTRL_NONE && parent_slot < 0) {
        /* コントロールには親が要る。 */
        g_last_error = 87;
        return 0;
    }
    if (ctrl == PE_CTRL_COMBOBOX) {
        /* 種別 (下位 2 ビット) が SIMPLE / DROPDOWN /
         * DROPDOWNLIST のどれでもないものは作成を
         * 失敗させる (段階 10)。オーナードローは
         * 段階 14 で CBS_SIMPLE の FIXED、段階 16 で
         * 全種別と VARIABLE に対応した。 */
        uint32_t kind = style & 3u;
        if (kind != CBS_SIMPLE && kind != CBS_DROPDOWN &&
            kind != CBS_DROPDOWNLIST) {
            g_last_error = 87;
            return 0;
        }
    }
    int slot = -1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (!g_windows[i].used) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        g_last_error = 87;
        return 0;
    }
    if (x == CW_USEDEFAULT) {
        x = 0;
        y = 0;
    }
    if (wdt == CW_USEDEFAULT) {
        wdt = 320;
        hgt = 240;
    }
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (wdt < 1) {
        wdt = 1;
    }
    if (hgt < 1) {
        hgt = 1;
    }
    /* 子窓の座標は親のクライアント原点からの相対指定。
     * pe_window にはサーフェス内の絶対座標で保持し、
     * 親の内側に切り取る。 */
    int32_t ax = x, ay = y;
    if (parent_slot >= 0) {
        pe_window *pw = &g_windows[parent_slot];
        ax += pw->x;
        ay += pw->y;
        if (ax >= pw->x + (int32_t)pw->w ||
            ay >= pw->y + (int32_t)pw->h) {
            g_last_error = 87;
            return 0;
        }
        if (ax + wdt > pw->x + (int32_t)pw->w) {
            wdt = pw->x + (int32_t)pw->w - ax;
        }
        if (ay + hgt > pw->y + (int32_t)pw->h) {
            hgt = pw->y + (int32_t)pw->h - ay;
        }
    } else {
        if (ax + wdt > COMPAT_FB_WIDTH) {
            wdt = COMPAT_FB_WIDTH - ax;
        }
        if (ay + hgt > COMPAT_FB_HEIGHT) {
            hgt = COMPAT_FB_HEIGHT - ay;
        }
    }
    if (wdt < 1 || hgt < 1) {
        g_last_error = 87;
        return 0;
    }
    pe_window *w = &g_windows[slot];
    memset(w, 0, sizeof(*w));
    w->used = 1;
    w->menu = -1;
    w->lb_sel = -1;
    w->cls = cls;
    w->parent = parent_slot;
    w->ctrl = ctrl;
    w->ctrl_id = menu;
    w->style = style;
    w->ex_style = ex_style; /* 段階 15: dwExStyle を保持 */
    w->wndproc = (cls >= 0) ? g_classes[cls].wndproc : 0;
    w->x = ax;
    w->y = ay;
    w->w = (uint32_t)wdt;
    w->h = (uint32_t)hgt;
    w->visible = (style & WS_VISIBLE) != 0;
    /* 有効/無効の初期値 (段階 8)。 */
    w->enabled = ((style & WS_DISABLED) == 0);
    if (ctrl == PE_CTRL_SCROLLBAR) {
        /* 範囲の既定は実物と同じ 0..100、位置 0。 */
        w->sb_min = 0;
        w->sb_max = 100;
        w->sb_pos = 0;
        w->sb_page = 0;
    }
    w->dirty = 1;
    w->seq = ++g_win_seq;
    if (parent_slot < 0) {
        /* トップレベル窓は重なり順の手前に入る。 */
        z_add_front(slot);
    }
    if (ctrl == PE_CTRL_EDIT) {
        /* EDIT の制限と選択の初期値 (段階 9)。文字列を
         * 入れる前に上限を決めておく。ES_PASSWORD は
         * 既定の伏せ字 '*' で始める (段階 11)。 */
        w->ed_limit = PE_EDIT_DEFAULT_LIMIT;
        w->ed_readonly = ((style & ES_READONLY) != 0);
        w->ed_pw = ((style & ES_PASSWORD) != 0) ? '*' : 0;
        w->sel_lo = w->sel_hi = 0;
    }
    if (ctrl == PE_CTRL_COMBOBOX) {
        /* 編集部の上限と選択の初期値 (段階 10)。 */
        w->ed_limit = PE_EDIT_DEFAULT_LIMIT;
        w->sel_lo = w->sel_hi = 0;
    }
    if (ctrl == PE_CTRL_LISTBOX ||
        ctrl == PE_CTRL_COMBOBOX) {
        w->lb_item_h = PE_LB_ROW_H;
        w->lb_caret = -1;
    }
    /* 文字列は win_set_text 経由で入れる (複数行 EDIT
     * の改行畳みとキャレット初期化のため、段階 7)。 */
    win_set_text(w, title);
    w->text_color = 0x000000;
    w->bk_color = 0xFFFFFF;
    w->pen = PE_STOCK_BASE + 7;   /* BLACK_PEN */
    w->brush = PE_STOCK_BASE + 0; /* WHITE_BRUSH */
    uint64_t hwnd = win_hwnd(slot);
    if (ctrl == PE_CTRL_NONE && parent_slot < 0 && menu != 0) {
        /* トップレベル窓の menu 引数は本物のメニュー
         * ハンドルとして付ける (段階 5)。 */
        int mi = menu_index(menu);
        if (mi < 0) {
            memset(w, 0, sizeof(*w));
            g_last_error = 87;
            return 0;
        }
        w->menu = mi;
    }
    if (ctrl != PE_CTRL_NONE) {
        /* コントロールはホスト実装: ゲストの WndProc
         * 呼び出しは無く、その場で描いてハンドルを返す。 */
        if (w->visible) {
            ctrl_paint_slot(slot);
        }
        if (win_is_owner_draw(w) && !lb_is_variable(w)) {
            /* オーナードロー固定高 (段階 14): ハンドルを
             * 返す前に親へ WM_MEASUREITEM を届けて
             * 行高を決める。依頼先が無い・構造体が
             * 置けない・枠が満杯なら、既定の行高の
             * ままハンドルを返す (描画自体はゲストが
             * 担い、DRAWITEM の配送は通常の経路で
             * 行われる)。可変高 (段階 16) は項目が
             * 無いので作成時には測らず、項目ごとの
             * 測定を追加のたびに届ける。 */
            uint64_t proc, ohwnd;
            if (od_owner(slot, &proc, &ohwnd) >= 0 &&
                od_measure_alloc(w) != 0 &&
                od_measure_fill(w) == 0) {
                if (call_push(PE_CALL_MEASURE, proc, ohwnd,
                              WM_MEASUREITEM, w->ctrl_id,
                              w->od_measure_ptr, hwnd) == 0) {
                    return 0; /* yield 中: final が hwnd */
                }
            }
        }
        return (int64_t)hwnd;
    }
    if (w->visible && parent_slot < 0) {
        g_active_win = slot;
        g_focus_win = slot;
    }
    /* CREATESTRUCT (80 バイト) をゲストヒープに作り、
     * WM_NCCREATE → WM_CREATE の順に届ける。並び:
     * lpCreateParams+0, hInstance+8, hMenu+16,
     * hwndParent+24, cy+32, cx+36, y+40, x+44, style+48,
     * lpszName+56, lpszClass+64, dwExStyle+72。
     * x/y は指定された相対値のまま渡す。 */
    uint64_t cs = heap_alloc(80);
    if (cs != 0 && compat_ptr_ok(cs, 80)) {
        uint8_t *q = (uint8_t *)(uintptr_t)cs;
        memset(q, 0, 80);
        *(uint64_t *)(q + 0) = param;
        *(uint64_t *)(q + 16) = menu;
        *(uint64_t *)(q + 24) = parent;
        *(int32_t *)(q + 32) = hgt;
        *(int32_t *)(q + 36) = wdt;
        *(int32_t *)(q + 40) = y;
        *(int32_t *)(q + 44) = x;
        *(uint32_t *)(q + 48) = style;
        *(uint64_t *)(q + 56) = name_ptr;
        *(uint64_t *)(q + 64) = class_arg;
        *(uint32_t *)(q + 72) = ex_style;
    }
    if (call_push(PE_CALL_CREATE, w->wndproc, hwnd, WM_NCCREATE,
                  0, cs, hwnd) != 0) {
        win_free(slot);
        g_last_error = 87;
        return 0;
    }
    return 0; /* yield 中: 戻り値はランナーが final で入れる */
}

/* GetMessage / PeekMessage 共通。 */
static int64_t win_get_message(compat_regs *r, int peek) {
    uint64_t out_ptr = r->rcx;
    /* フィルタ (hwnd / 範囲) は未対応: 全メッセージが対象。
     * PeekMessage の remove は第 5 引数 (PM_REMOVE=1)。 */
    int remove = !peek || (stack_arg(r, 5) & 1);
    pe_msg m;
    uint64_t result = 0;
    int have = gui_try_message(&m, 0, &result);
    if (have == 1) {
        if (msg_write(out_ptr, &m) != 0) {
            g_last_error = 998;
            return -1;
        }
        if (m.msg == WM_KEYDOWN) {
            g_last_key_vk = m.wp;
            g_last_key_ch = m.ch;
        }
        if (remove) {
            gui_try_message(&m, 1, &result);
        }
        return (int64_t)result;
    }
    if (peek) {
        return 0;
    }
    /* 待ちに入る (yield)。 */
    if (g_wait_len >= PE_WAIT_DEPTH) {
        g_last_error = 87;
        return -1;
    }
    pe_wait *wt = &g_waits[g_wait_len++];
    wt->active = 1;
    wt->filled = 0;
    wt->out_ptr = out_ptr;
    wt->result = 0;
    g_yield = PE_GUI_Y_WAIT;
    gui_yield_pending = 1;
    return 0; /* yield 中 */
}

/* コントロール宛のメッセージはホストがその場で処理する
 * (ゲストの WndProc は呼ばない)。SendMessage /
 * DispatchMessage の両方から使う。 */
static int64_t ctrl_send_message(int wi, uint32_t msg,
                                 uint64_t wp, uint64_t lp) {
    pe_window *w = &g_windows[wi];
    switch (msg) {
    case WM_SETTEXT: {
        /* EDIT の上限引き上げ (段階 9) に合わせて
         * 受け側も 512 へ広げる。窓タイトル等は
         * win_set_text が内部で切り取る。 */
        char text[512];
        if (guest_copy_in_str(lp, text, sizeof(text)) != 0) {
            g_last_error = 998;
            return 0;
        }
        edit_prog_set_snapshot(w);
        win_set_text(w, text);
        ctrl_paint_slot(wi);
        return 1;
    }
    case WM_GETTEXT: {
        int32_t max = (int32_t)(uint32_t)wp;
        if (max <= 0 || !compat_ptr_ok(lp, (size_t)max)) {
            g_last_error = 998;
            return 0;
        }
        return (int64_t)win_copy_text_out(
            w, (char *)(uintptr_t)lp, (size_t)max);
    }
    case WM_GETTEXTLENGTH:
        return (int64_t)win_text_len(w);
    case BM_GETCHECK:
        return (w->ctrl == PE_CTRL_BUTTON && w->checked) ? 1 : 0;
    case BM_SETCHECK:
        if (w->ctrl == PE_CTRL_BUTTON) {
            w->checked = (wp != 0);
            ctrl_paint_slot(wi);
        }
        return 0;
    case BM_CLICK:
        if (w->ctrl == PE_CTRL_BUTTON) {
            button_click(wi);
        }
        return 0;
    case LB_ADDSTRING:
    case LB_INSERTSTRING: {
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        char item[PE_LB_ITEM_LEN];
        if (guest_copy_in_str(lp, item, sizeof(item)) != 0) {
            g_last_error = 998;
            return LB_ERR;
        }
        int at;
        if ((w->style & LBS_SORT) != 0) {
            /* LBS_SORT (段階 12): 追加も挿入も、指定
             * 位置ではなく並び順の位置へ入る (コンボの
             * CBS_SORT と同じ比較)。 */
            at = w->lb_count;
            for (int k = 0; k < w->lb_count; k++) {
                if (cb_item_cmp(item, w->lb_items[k]) < 0) {
                    at = k;
                    break;
                }
            }
        } else if (msg == LB_ADDSTRING) {
            at = w->lb_count;
        } else if (wp == (uint64_t)-1) {
            at = w->lb_count;
        } else if ((int64_t)wp < 0 || (int)wp > w->lb_count) {
            return LB_ERR;
        } else {
            at = (int)wp;
        }
        if (w->lb_count >= PE_LB_MAX_ITEMS) {
            return LB_ERR;
        }
        for (int k = w->lb_count; k > at; k--) {
            memcpy(w->lb_items[k], w->lb_items[k - 1],
                   PE_LB_ITEM_LEN);
            w->lb_data[k] = w->lb_data[k - 1];
        }
        size_t il = strlen(item);
        memcpy(w->lb_items[at], item, il + 1);
        w->lb_data[at] = 0;
        w->lb_count++;
        lb_after_insert(w, at);
        ctrl_paint_slot(wi);
        return at;
    }
    case LB_DELETESTRING: {
        if (w->ctrl != PE_CTRL_LISTBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        int at = (int)wp;
        for (int k = at; k + 1 < w->lb_count; k++) {
            memcpy(w->lb_items[k], w->lb_items[k + 1],
                   PE_LB_ITEM_LEN);
            w->lb_data[k] = w->lb_data[k + 1];
        }
        w->lb_count--;
        lb_after_delete(w, at);
        if (w->lb_sel == at) {
            w->lb_sel = -1;
        } else if (w->lb_sel > at) {
            w->lb_sel--;
        }
        if (w->lb_top > w->lb_count) {
            w->lb_top = w->lb_count;
        }
        ctrl_paint_slot(wi);
        return w->lb_count;
    }
    case LB_RESETCONTENT:
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        w->lb_count = 0;
        w->lb_sel = -1;
        w->lb_top = 0;
        lb_after_reset(w);
        ctrl_paint_slot(wi);
        return 0;
    case LB_SETCURSEL: {
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        if ((int64_t)wp == -1) {
            w->lb_sel = -1;
            ctrl_paint_slot(wi);
            return LB_ERR;
        }
        if ((int64_t)wp < 0 || (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        lb_select(wi, (int)wp, 0);
        return (int)wp;
    }
    case LB_GETCURSEL:
        if (w->ctrl != PE_CTRL_LISTBOX || w->lb_sel < 0) {
            return LB_ERR;
        }
        return w->lb_sel;
    case LB_SETCARETINDEX: {
        /* キャレット (フォーカス項目) の設定 (段階 16)。
         * 選択とは独立に動かせる実物の概念として導入
         * した (キー操作はキャレットと選択を一緒に
         * 動かし、クリックもキャレットを置く)。
         * wParam = 項目の添字、lParam != 0 なら
         * キャレットが見える位置までスクロールする。
         * 範囲外は LB_ERR。 */
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        if ((int64_t)wp < 0 || (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        w->lb_caret = (int)wp;
        if (lp != 0) {
            lb_caret_ensure_visible(w);
        }
        ctrl_paint_slot(wi);
        return 0;
    }
    case LB_GETCARETINDEX:
        /* キャレットの添字 (段階 16)。項目が無い
         * ときは 0 を返す (実物の振る舞いに合わせた
         * 近似: この層では未設定 = -1 の内部表現)。 */
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        return (w->lb_caret >= 0) ? w->lb_caret : 0;
    case LB_GETCOUNT:
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        return w->lb_count;
    case LB_GETTEXT: {
        if (w->ctrl != PE_CTRL_LISTBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        size_t il = strlen(w->lb_items[(int)wp]);
        if (!compat_ptr_ok(lp, il + 1)) {
            g_last_error = 998;
            return LB_ERR;
        }
        memcpy((void *)(uintptr_t)lp, w->lb_items[(int)wp],
               il + 1);
        return (int64_t)il;
    }
    case LB_GETTEXTLEN:
        if (w->ctrl != PE_CTRL_LISTBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        return (int64_t)strlen(w->lb_items[(int)wp]);
    /* 項目データと検索 (段階 12)。対象でない
     * コントロールへ送られたら LB_ERR。 */
    case LB_GETITEMDATA:
        if (w->ctrl != PE_CTRL_LISTBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        return (int64_t)(int32_t)w->lb_data[(int)wp];
    case LB_SETITEMDATA:
        if (w->ctrl != PE_CTRL_LISTBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return LB_ERR;
        }
        w->lb_data[(int)wp] = (uint32_t)lp;
        return 1;
    case LB_FINDSTRING:
    case LB_FINDSTRINGEXACT:
    case LB_SELECTSTRING: {
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        char pat[PE_LB_ITEM_LEN];
        if (guest_copy_in_str(lp, pat, sizeof(pat)) != 0) {
            g_last_error = 998;
            return LB_ERR;
        }
        int idx = lb_str_find(w, (int32_t)(uint32_t)wp, pat,
                              msg == LB_FINDSTRINGEXACT);
        if (idx < 0) {
            return LB_ERR;
        }
        if (msg == LB_SELECTSTRING) {
            /* 実物と同じく LBN_SELCHANGE を親へ送る。 */
            lb_select(wi, idx, 1);
        }
        return idx;
    }
    /* COMBOBOX の CB_* (段階 10)。項目の保管は
     * LISTBOX と共用する。対象でないコントロールへ
     * 送られたら CB_ERR。 */
    case CB_ADDSTRING:
    case CB_INSERTSTRING: {
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        char item[PE_LB_ITEM_LEN];
        if (guest_copy_in_str(lp, item, sizeof(item)) != 0) {
            g_last_error = 998;
            return CB_ERR;
        }
        int at;
        if (msg == CB_INSERTSTRING) {
            if ((int64_t)wp == -1) {
                at = w->lb_count;
            } else if ((int64_t)wp < 0 ||
                       (int)wp > w->lb_count) {
                return CB_ERR;
            } else {
                at = (int)wp;
            }
        } else if ((w->style & CBS_SORT) != 0) {
            at = w->lb_count;
            for (int k = 0; k < w->lb_count; k++) {
                if (cb_item_cmp(item, w->lb_items[k]) < 0) {
                    at = k;
                    break;
                }
            }
        } else {
            at = w->lb_count;
        }
        at = cb_insert_at(w, at, item);
        if (at < 0) {
            return CB_ERR;
        }
        ctrl_paint_slot(wi);
        return at;
    }
    case CB_DELETESTRING: {
        if (w->ctrl != PE_CTRL_COMBOBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        int at = (int)wp;
        for (int k = at; k + 1 < w->lb_count; k++) {
            memcpy(w->lb_items[k], w->lb_items[k + 1],
                   PE_LB_ITEM_LEN);
            w->lb_data[k] = w->lb_data[k + 1];
        }
        w->lb_count--;
        lb_after_delete(w, at);
        if (w->lb_sel == at) {
            w->lb_sel = -1;
            if ((w->style & 3u) == CBS_DROPDOWNLIST) {
                w->title[0] = '\0';
                w->caret = 0;
                w->sel_lo = w->sel_hi = 0;
            }
        } else if (w->lb_sel > at) {
            w->lb_sel--;
        }
        if (w->lb_top > w->lb_count) {
            w->lb_top = w->lb_count;
        }
        ctrl_paint_slot(wi);
        return w->lb_count;
    }
    case CB_RESETCONTENT:
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        if (g_cbdrop.open && g_cbdrop.win == wi) {
            cb_drop_close(0);
        }
        w->lb_count = 0;
        w->lb_sel = -1;
        w->lb_top = 0;
        lb_after_reset(w);
        w->title[0] = '\0';
        w->caret = 0;
        w->sel_lo = w->sel_hi = 0;
        ctrl_paint_slot(wi);
        return 0;
    case CB_GETCOUNT:
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        return w->lb_count;
    case CB_GETCURSEL:
        if (w->ctrl != PE_CTRL_COMBOBOX || w->lb_sel < 0) {
            return CB_ERR;
        }
        return w->lb_sel;
    case CB_SETCURSEL: {
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        if ((int64_t)wp == -1) {
            /* 選択解除。戻り値は実物と同じ CB_ERR。 */
            cb_set_sel(wi, -1, 0);
            return CB_ERR;
        }
        if ((int64_t)wp < 0 || (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        cb_set_sel(wi, (int)wp, 0);
        return (int)wp;
    }
    case CB_GETLBTEXT: {
        if (w->ctrl != PE_CTRL_COMBOBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        size_t il = strlen(w->lb_items[(int)wp]);
        if (!compat_ptr_ok(lp, il + 1)) {
            g_last_error = 998;
            return CB_ERR;
        }
        memcpy((void *)(uintptr_t)lp, w->lb_items[(int)wp],
               il + 1);
        return (int64_t)il;
    }
    case CB_GETLBTEXTLEN:
        if (w->ctrl != PE_CTRL_COMBOBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        return (int64_t)strlen(w->lb_items[(int)wp]);
    /* 項目データと検索 (段階 12)。対象でない
     * コントロールへ送られたら CB_ERR。 */
    case CB_GETITEMDATA:
        if (w->ctrl != PE_CTRL_COMBOBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        return (int64_t)(int32_t)w->lb_data[(int)wp];
    case CB_SETITEMDATA:
        if (w->ctrl != PE_CTRL_COMBOBOX || (int64_t)wp < 0 ||
            (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        w->lb_data[(int)wp] = (uint32_t)lp;
        return 1;
    case CB_FINDSTRING:
    case CB_FINDSTRINGEXACT:
    case CB_SELECTSTRING: {
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        char pat[PE_LB_ITEM_LEN];
        if (guest_copy_in_str(lp, pat, sizeof(pat)) != 0) {
            g_last_error = 998;
            return CB_ERR;
        }
        int idx = lb_str_find(w, (int32_t)(uint32_t)wp, pat,
                              msg == CB_FINDSTRINGEXACT);
        if (idx < 0) {
            return CB_ERR;
        }
        if (msg == CB_SELECTSTRING) {
            /* 実物と同じく CBN_SELCHANGE を親へ送る。 */
            cb_set_sel(wi, idx, 1);
        }
        return idx;
    }
    case CB_GETEDITSEL: {
        if (w->ctrl != PE_CTRL_COMBOBOX ||
            (w->style & 3u) == CBS_DROPDOWNLIST) {
            return CB_ERR;
        }
        edit_fix_sel(w);
        uint32_t lo = (uint32_t)w->sel_lo;
        uint32_t hi = (uint32_t)w->sel_hi;
        if (wp != 0 && guest_write_u32(wp, lo) != 0) {
            g_last_error = 998;
            return CB_ERR;
        }
        if (lp != 0 && guest_write_u32(lp, hi) != 0) {
            g_last_error = 998;
            return CB_ERR;
        }
        return (int64_t)(lo | ((uint64_t)hi << 16));
    }
    case CB_SETEDITSEL: {
        if (w->ctrl != PE_CTRL_COMBOBOX ||
            (w->style & 3u) == CBS_DROPDOWNLIST) {
            return CB_ERR;
        }
        /* 選択範囲は lParam の下位/上位ワード。 */
        int32_t start = (int32_t)(uint16_t)(lp & 0xFFFFu);
        int32_t end = (int32_t)(uint16_t)((lp >> 16) &
                                          0xFFFFu);
        int len = (int)strlen(w->title);
        if ((lp & 0xFFFFu) == 0xFFFFu) {
            /* 開始 -1: 選択を解く (キャレットはそのまま)。 */
            edit_fix_sel(w);
            w->sel_lo = w->sel_hi = w->caret;
            ctrl_paint_slot(wi);
            return 1;
        }
        if ((lp >> 16) == 0xFFFFu) {
            end = len;
        }
        if (start > len) {
            start = len;
        }
        if (end > len) {
            end = len;
        }
        w->sel_lo = (start < end) ? start : end;
        w->sel_hi = (start < end) ? end : start;
        w->caret = end;
        ctrl_paint_slot(wi);
        return 1;
    }
    case CB_LIMITTEXT: {
        if (w->ctrl != PE_CTRL_COMBOBOX ||
            (w->style & 3u) == CBS_DROPDOWNLIST) {
            return CB_ERR;
        }
        uint32_t lim = (uint32_t)wp;
        if (lim == 0 || lim > PE_EDIT_MAX_LIMIT) {
            lim = PE_EDIT_MAX_LIMIT;
        }
        w->ed_limit = (int)lim;
        return 1;
    }
    case CB_SHOWDROPDOWN: {
        if (w->ctrl != PE_CTRL_COMBOBOX ||
            (w->style & 3u) == CBS_SIMPLE) {
            return CB_ERR;
        }
        if (wp != 0) {
            cb_drop_open(wi);
        } else if (g_cbdrop.open && g_cbdrop.win == wi) {
            cb_drop_close(0);
        }
        return 1;
    }
    case CB_GETDROPPEDSTATE:
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        return (g_cbdrop.open && g_cbdrop.win == wi) ? 1 : 0;
    case CB_GETDROPPEDCONTROLRECT: {
        /* ドロップした状態のコンボ全体の矩形 (段階 13)。
         * 編集部とリスト部の和集合で、リスト部の配置は
         * cb_drop_open と同じ計算 (開いている間は実際に
         * 開いている矩形) を使う。CBS_SIMPLE では一覧が
         * 常時見えているので窓そのものの矩形。 */
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        if (!compat_ptr_ok(lp, 16)) {
            g_last_error = 998;
            return 0;
        }
        int32_t left = w->x, top = w->y;
        int32_t right = w->x + (int32_t)w->w;
        int32_t bottom = w->y + (int32_t)w->h;
        if ((w->style & 3u) != CBS_SIMPLE) {
            int32_t lx, ly;
            uint32_t lw, lh;
            if (g_cbdrop.open && g_cbdrop.win == wi) {
                lx = g_cbdrop.x;
                ly = g_cbdrop.y;
                lw = g_cbdrop.w;
                lh = g_cbdrop.h;
            } else {
                cb_drop_geom(w, &lx, &ly, &lw, &lh);
            }
            if (lx < left) {
                left = lx;
            }
            if (ly < top) {
                top = ly;
            }
            if (lx + (int32_t)lw > right) {
                right = lx + (int32_t)lw;
            }
            bottom = w->y + PE_CB_EDIT_H;
            if (ly + (int32_t)lh > bottom) {
                bottom = ly + (int32_t)lh;
            }
        }
        guest_write_u32(lp + 0, (uint32_t)left);
        guest_write_u32(lp + 4, (uint32_t)top);
        guest_write_u32(lp + 8, (uint32_t)right);
        guest_write_u32(lp + 12, (uint32_t)bottom);
        return 1;
    }
    case CB_GETITEMHEIGHT:
        /* 項目の高さ (段階 13)。wParam = -1 は選択欄
         * (編集部)、それ以外は項目の添字。オーナー
         * ドロー (段階 14) では測定済みの行高を返す。
         * 段階 16: VARIABLE では項目ごとの高さを返す。 */
        if (w->ctrl != PE_CTRL_COMBOBOX) {
            return CB_ERR;
        }
        if ((int32_t)(uint32_t)wp == -1) {
            return PE_CB_EDIT_H;
        }
        if ((int64_t)wp < 0 || (int)wp >= w->lb_count) {
            return CB_ERR;
        }
        return lb_h_at(w, (int)wp);
    case LB_GETITEMHEIGHT:
        /* 項目の高さ (段階 13)。FIXED では添字に
         * よらず行高そのもの (段階 14 でオーナー
         * ドローの測定値もここに反映される)。
         * 段階 16: VARIABLE では項目ごとの高さを
         * 返し、範囲外の添字は LB_ERR。 */
        if (w->ctrl != PE_CTRL_LISTBOX) {
            return LB_ERR;
        }
        if (lb_is_variable(w)) {
            if ((int64_t)wp < 0 ||
                (int)wp >= w->lb_count) {
                return LB_ERR;
            }
            return lb_h_at(w, (int)wp);
        }
        return lb_row_h(w);
    /* スクロールバー宛の SBM_* (段階 8)。対象でない
     * コントロールへ送られたら 0 を返す。 */
    case SBM_SETPOS:
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        return sb_apply_pos(wi, (int32_t)(uint32_t)wp,
                            lp != 0);
    case SBM_GETPOS:
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        return w->sb_pos;
    case SBM_SETRANGE:
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        sb_apply_range(wi, (int32_t)(uint32_t)wp,
                       (int32_t)(uint32_t)lp, 0);
        return 1;
    case SBM_SETRANGEREDRAW:
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        sb_apply_range(wi, (int32_t)(uint32_t)wp,
                       (int32_t)(uint32_t)lp, 1);
        return 1;
    case SBM_GETRANGE:
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        if (guest_write_u32(wp, (uint32_t)w->sb_min) != 0 ||
            guest_write_u32(lp, (uint32_t)w->sb_max) != 0) {
            g_last_error = 998;
            return 0;
        }
        return 1;
    case SBM_SETSCROLLINFO: {
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        int rc = sb_set_info(wi, lp, wp != 0);
        return (rc < 0) ? 0 : rc;
    }
    case SBM_GETSCROLLINFO:
        if (w->ctrl != PE_CTRL_SCROLLBAR) {
            return 0;
        }
        return sb_get_info(wi, lp);
    /* EDIT の EM_* (段階 9)。座標はすべてゲスト側
     * (複数行では改行を 2 文字と数える) で受け渡す。
     * EDIT 以外へ送られたら 0 を返す。 */
    case EM_GETSEL: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        edit_fix_sel(w);
        uint32_t lo = (uint32_t)edit_to_ext(w, w->sel_lo);
        uint32_t hi = (uint32_t)edit_to_ext(w, w->sel_hi);
        if (wp != 0 && guest_write_u32(wp, lo) != 0) {
            g_last_error = 998;
            return 0;
        }
        if (lp != 0 && guest_write_u32(lp, hi) != 0) {
            g_last_error = 998;
            return 0;
        }
        return (int64_t)(lo | ((uint64_t)hi << 16));
    }
    case EM_SETSEL: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        int32_t start = (int32_t)(uint32_t)wp;
        int32_t end = (int32_t)(uint32_t)lp;
        int ext_len = (int)win_text_len(w);
        if (start < 0) {
            /* -1: 選択を解く (キャレットはそのまま)。 */
            edit_fix_sel(w);
            w->sel_lo = w->sel_hi = w->caret;
            ctrl_paint_slot(wi);
            return 0;
        }
        if (end < 0) {
            end = ext_len;
        }
        if (start > ext_len) {
            start = ext_len;
        }
        if (end > ext_len) {
            end = ext_len;
        }
        int ilo = edit_to_int(w, (start < end) ? start : end);
        int ihi = edit_to_int(w, (start < end) ? end : start);
        w->sel_lo = ilo;
        w->sel_hi = ihi;
        w->caret = edit_to_int(w, end);
        if (edit_is_multiline(w)) {
            edit_ensure_caret_visible(w);
        }
        ctrl_paint_slot(wi);
        return 0;
    }
    case EM_REPLACESEL: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        if (w->ed_readonly) {
            /* 読み取り専用では置換も拒む (段階 11 で
             * pe.h の記述どおりに統一)。 */
            return 0;
        }
        char raw[512];
        if (guest_copy_in_str(lp, raw, sizeof(raw)) != 0) {
            g_last_error = 998;
            return 0;
        }
        /* 内部形式へ畳む: 複数行は改行を '\n' に、
         * 単一行は改行を取り除く。 */
        char ins[512];
        size_t m = 0;
        int ml = edit_is_multiline(w);
        for (size_t i = 0; raw[i] != '\0' &&
                        m + 1 < sizeof(ins); i++) {
            if (raw[i] == '\r') {
                if (raw[i + 1] == '\n') {
                    i++;
                }
                if (ml) {
                    ins[m++] = '\n';
                }
            } else if (raw[i] == '\n') {
                if (ml) {
                    ins[m++] = '\n';
                }
            } else {
                ins[m++] = raw[i];
            }
        }
        ins[m] = '\0';
        edit_fix_sel(w);
        int rc = edit_mutate(w, w->sel_lo, w->sel_hi, ins);
        if (rc < 0) {
            return 0;
        }
        if (ml) {
            edit_ensure_caret_visible(w);
        }
        ctrl_paint_slot(wi);
        if (w->parent >= 0 && g_windows[w->parent].used) {
            uint64_t cwp = ((uint64_t)EN_CHANGE << 16) |
                           (w->ctrl_id & 0xFFFFu);
            queue_push(win_hwnd(w->parent), WM_COMMAND, cwp,
                       win_hwnd(wi), 0);
        }
        return 0;
    }
    case EM_GETLINECOUNT:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        return edit_is_multiline(w) ? edit_line_count(w) : 1;
    case EM_LINEINDEX: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        int line = (int32_t)(uint32_t)wp;
        if (line < 0) {
            int col;
            edit_caret_line_col(w, &line, &col);
        }
        int start = edit_line_start(w, line);
        if (start < 0) {
            return -1;
        }
        return edit_to_ext(w, start);
    }
    case EM_LINELENGTH: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        int at = (int32_t)(uint32_t)wp;
        int line;
        if (at < 0) {
            int col;
            edit_caret_line_col(w, &line, &col);
        } else {
            int ii = edit_to_int(w, at);
            int cur = 0;
            int start = 0;
            while (start < ii && w->title[start] != '\0') {
                if (w->title[start] == '\n') {
                    cur++;
                }
                start++;
            }
            line = cur;
        }
        int start = edit_line_start(w, line);
        if (start < 0) {
            return 0;
        }
        int n = 0;
        while (w->title[start + n] != '\0' &&
               w->title[start + n] != '\n') {
            n++;
        }
        return n;
    }
    case EM_SETLIMITTEXT: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        uint32_t lim = (uint32_t)wp;
        if (lim == 0 || lim > PE_EDIT_MAX_LIMIT) {
            lim = PE_EDIT_MAX_LIMIT;
        }
        w->ed_limit = (int)lim;
        return 0;
    }
    case EM_GETLIMITTEXT:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        return w->ed_limit;
    case EM_SETREADONLY:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        w->ed_readonly = (wp != 0);
        return 1;
    /* EDIT の段階 11 追加分: 取り消し、行取得、変更
     * フラグ、パスワード文字。 */
    case EM_CANUNDO:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        return w->ed_canundo ? 1 : 0;
    case EM_UNDO: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        if (!w->ed_canundo) {
            return 0;
        }
        /* 現在状態とスナップショットを交換する
         * (単一段の意味論: 2 回目の EM_UNDO は
         * やり直し相当になる)。 */
        char cur[512];
        strcpy(cur, w->title);
        int cc = w->caret, cl = w->sel_lo, ch = w->sel_hi;
        strcpy(w->title, w->ed_undo);
        w->caret = w->ed_undo_caret;
        w->sel_lo = w->ed_undo_lo;
        w->sel_hi = w->ed_undo_hi;
        strcpy(w->ed_undo, cur);
        w->ed_undo_caret = cc;
        w->ed_undo_lo = cl;
        w->ed_undo_hi = ch;
        w->ed_modify = 1;
        edit_fix_sel(w);
        if (edit_is_multiline(w)) {
            edit_ensure_caret_visible(w);
        }
        ctrl_paint_slot(wi);
        if (w->parent >= 0 && g_windows[w->parent].used) {
            uint64_t cwp = ((uint64_t)EN_CHANGE << 16) |
                           (w->ctrl_id & 0xFFFFu);
            queue_push(win_hwnd(w->parent), WM_COMMAND, cwp,
                       win_hwnd(wi), 0);
        }
        return 1;
    }
    case EM_GETLINE: {
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        int line = (int32_t)(uint32_t)wp;
        int start = edit_line_start(w, line);
        if (start < 0) {
            return 0;
        }
        /* バッファ先頭の WORD が受け側の文字数。 */
        if (!compat_ptr_ok(lp, 2)) {
            g_last_error = 998;
            return 0;
        }
        uint32_t cap = *(const uint16_t *)(uintptr_t)lp;
        if (cap == 0) {
            return 0;
        }
        int n = 0;
        while (w->title[start + n] != '\0' &&
               w->title[start + n] != '\n') {
            n++;
        }
        int take = (n < (int)cap) ? n : (int)cap;
        if (take > 0 &&
            !compat_ptr_ok(lp + 2, (size_t)take)) {
            g_last_error = 998;
            return 0;
        }
        /* 終端は付けない (実物の意味論)。 */
        memcpy((void *)(uintptr_t)(lp + 2),
               &w->title[start], (size_t)take);
        return take;
    }
    case EM_GETMODIFY:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        return w->ed_modify ? 1 : 0;
    case EM_SETMODIFY:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        w->ed_modify = (wp != 0);
        return 0;
    case EM_SETPASSWORDCHAR:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        w->ed_pw = (uint32_t)(wp & 0xFFu);
        ctrl_paint_slot(wi);
        return 0;
    case EM_GETPASSWORDCHAR:
        if (w->ctrl != PE_CTRL_EDIT) {
            return 0;
        }
        return (int64_t)w->ed_pw;
    default:
        return 0;
    }
}

static int64_t win_dispatch_message(compat_regs *r) {
    uint64_t p = r->rcx;
    if (!compat_ptr_ok(p, 48)) {
        g_last_error = 998;
        return 0;
    }
    const uint8_t *q = (const uint8_t *)(uintptr_t)p;
    uint64_t hwnd = *(const uint64_t *)(q + 0);
    uint32_t msg = *(const uint32_t *)(q + 8);
    uint64_t wp = *(const uint64_t *)(q + 16);
    uint64_t lp = *(const uint64_t *)(q + 24);
    int wi = win_index(hwnd);
    if (msg == WM_TIMER && lp != 0) {
        /* TIMERPROC 形式 (段階 7): 実物と同じく
         * DispatchMessage が lParam のコールバックを
         * 直接呼ぶ。第 4 引数は lParam ではなく現在
         * tick。宛先がコントロールなら通常の経路へ。 */
        if (wi >= 0 &&
            g_windows[wi].ctrl != PE_CTRL_NONE) {
            return ctrl_send_message(wi, msg, wp, lp);
        }
        if (hwnd != 0 && wi < 0) {
            return 0;
        }
        if (call_push(PE_CALL_DISPATCH, lp, hwnd, WM_TIMER,
                      wp, pe_now(), 0) != 0) {
            g_last_error = 87;
            return 0;
        }
        return 0; /* yield 中 */
    }
    if (wi < 0) {
        return 0;
    }
    if (msg == DM_GETDEFID || msg == DM_SETDEFID) {
        /* ダイアログマネージャのメッセージ (段階 10):
         * DispatchMessage 経由でもホストが処理する
         * (DlgProc へは回さない、実物と同じ)。
         * ダイアログでない窓では通常の配送へ落とす
         * (0x0400 は WM_USER でもあるため)。 */
        int di = dlg_by_win(wi);
        if (di >= 0) {
            if (msg == DM_SETDEFID) {
                g_dlgs[di].defid = (int32_t)(uint32_t)wp;
                g_dlgs[di].defid_set = 1;
                return 1;
            }
            return g_dlgs[di].defid_set
                       ? (int64_t)(((uint64_t)0x534Bu << 16) |
                                   (uint32_t)g_dlgs[di].defid)
                       : 0;
        }
    }
    if (g_windows[wi].ctrl != PE_CTRL_NONE) {
        return ctrl_send_message(wi, msg, wp, lp);
    }
    if (call_push(PE_CALL_DISPATCH, g_windows[wi].wndproc, hwnd,
                  msg, wp, lp, 0) != 0) {
        g_last_error = 87;
        return 0;
    }
    return 0; /* yield 中: WndProc の戻り値が結果になる */
}

static int64_t win_send_message(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        return 0;
    }
    uint32_t msg = (uint32_t)r->rdx;
    if (msg == DM_GETDEFID || msg == DM_SETDEFID) {
        /* 既定ボタン ID (段階 10): ダイアログ宛のとき
         * だけ横取りする。0x0400 は WM_USER でもある
         * ので、通常の窓では従来どおり WndProc へ
         * 届ける。 */
        int di = dlg_by_win(wi);
        if (di >= 0) {
            if (msg == DM_SETDEFID) {
                g_dlgs[di].defid = (int32_t)(uint32_t)r->r8;
                g_dlgs[di].defid_set = 1;
                return 1;
            }
            return g_dlgs[di].defid_set
                       ? (int64_t)(((uint64_t)0x534Bu << 16) |
                                   (uint32_t)g_dlgs[di].defid)
                       : 0;
        }
    }
    if (g_windows[wi].ctrl != PE_CTRL_NONE) {
        return ctrl_send_message(wi, (uint32_t)r->rdx, r->r8,
                                 r->r9);
    }
    if (call_push(PE_CALL_DISPATCH, g_windows[wi].wndproc,
                  r->rcx, (uint32_t)r->rdx, r->r8, r->r9,
                  0) != 0) {
        g_last_error = 87;
        return 0;
    }
    return 0; /* yield 中 */
}

/* MessageBoxA (段階 4): MB_OK (0) と MB_OKCANCEL (1)
 * のみ。箱を描いてモーダル待ちに入る (yield)。それ以外
 * の種別は失敗を返す。 */
static int64_t win_message_box(compat_regs *r) {
    uint32_t type = (uint32_t)r->r9;
    if ((type & 0xFu) > 1 || g_msgbox.active) {
        g_last_error = 87;
        return 0;
    }
    memset(&g_msgbox, 0, sizeof(g_msgbox));
    g_msgbox.has_cancel = ((type & 0xFu) == 1);
    if (r->rdx != 0 &&
        guest_copy_in_str(r->rdx, g_msgbox.text,
                          sizeof(g_msgbox.text)) != 0) {
        g_last_error = 998;
        return 0;
    }
    if (r->r8 != 0 &&
        guest_copy_in_str(r->r8, g_msgbox.caption,
                          sizeof(g_msgbox.caption)) != 0) {
        g_last_error = 998;
        return 0;
    }
    g_msgbox.x = (COMPAT_FB_WIDTH - PE_MB_W) / 2;
    g_msgbox.y = (COMPAT_FB_HEIGHT - PE_MB_H) / 2;
    g_msgbox.active = 1;
    msgbox_paint();
    g_yield = PE_GUI_Y_MSGBOX;
    gui_yield_pending = 1;
    return 0; /* yield 中: 結果 (IDOK/IDCANCEL) は final で入る */
}

/* ---- メニューの API (段階 5) ---- */

static int64_t win_create_menu(void) {
    for (int i = 0; i < PE_MAX_MENUS; i++) {
        if (!g_menus[i].used) {
            memset(&g_menus[i], 0, sizeof(g_menus[i]));
            g_menus[i].used = 1;
            return (int64_t)menu_handle(i);
        }
    }
    g_last_error = 87;
    return 0;
}

static int64_t win_append_menu(compat_regs *r) {
    int mi = menu_index(r->rcx);
    if (mi < 0) {
        g_last_error = 1409; /* ERROR_INVALID_MENU_HANDLE */
        return 0;
    }
    pe_menu *m = &g_menus[mi];
    if (m->count >= PE_MENU_MAX_ITEMS) {
        g_last_error = 87;
        return 0;
    }
    uint32_t flags = (uint32_t)r->rdx;
    pe_menu_item *it = &m->items[m->count];
    memset(it, 0, sizeof(*it));
    it->sub = -1;
    it->flags = flags;
    int od = (flags & MF_OWNERDRAW) != 0 &&
             (flags & MF_SEPARATOR) == 0;
    if ((flags & MF_SEPARATOR) != 0) {
        it->id = 0;
    } else if ((flags & MF_POPUP) != 0) {
        int sub = menu_index(r->r8);
        if (sub < 0) {
            g_last_error = 1409;
            return 0;
        }
        it->sub = sub;
        it->id = 0;
        if (od) {
            /* MF_OWNERDRAW: 第 4 引数は文字列ではなく
             * 項目データ (段階 15)。 */
            it->data = (uint32_t)r->r9;
        } else if (r->r9 != 0 &&
                   guest_copy_in_str(r->r9, it->text,
                                     sizeof(it->text)) != 0) {
            g_last_error = 998;
            return 0;
        }
    } else {
        it->id = (uint32_t)r->r8;
        if (od) {
            it->data = (uint32_t)r->r9;
        } else if (r->r9 == 0 ||
                   guest_copy_in_str(r->r9, it->text,
                                     sizeof(it->text)) != 0) {
            g_last_error = 998;
            return 0;
        }
    }
    m->count++;
    /* 段階 15: 追加した項目 (またはそのサブツリー) が
     * 未測定のオーナードローで、所有者窓が分かるなら
     * この境界で測定連鎖を届ける。所有者が分からない
     * ものは SetMenu / TrackPopupMenu の境界で測る。 */
    if (od || it->sub >= 0) {
        int owner = menu_find_owner(mi);
        if (owner >= 0 &&
            menu_measure_start(owner, 1, 0)) {
            return 0; /* yield 中 */
        }
    }
    return 1;
}

static int64_t win_set_menu(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    pe_window *w = &g_windows[wi];
    if (w->ctrl != PE_CTRL_NONE || w->parent >= 0) {
        /* メニューはトップレベル窓だけに付く。 */
        g_last_error = 87;
        return 0;
    }
    int mi = -1;
    if (r->rdx != 0) {
        mi = menu_index(r->rdx);
        if (mi < 0) {
            g_last_error = 1409;
            return 0;
        }
    }
    if (g_popup.open && g_popup.bar_win == wi) {
        popup_close(1);
    }
    w->menu = mi;
    if (mi >= 0) {
        menu_paint_bar(wi);
        /* 段階 15: 未測定のオーナードロー項目が
         * あれば、戻る前に測定連鎖で届ける。 */
        if (menu_measure_start(wi, 1, 0)) {
            return 0; /* yield 中 */
        }
    } else {
        w->dirty = 1;
    }
    return 1;
}

static int64_t win_destroy_menu(compat_regs *r) {
    int mi = menu_index(r->rcx);
    if (mi < 0) {
        g_last_error = 1409;
        return 0;
    }
    if (g_popup.open) {
        int shown = 0;
        for (int li = 0; li < g_popup.n; li++) {
            if (g_popup.lv[li].menu == mi) {
                shown = 1;
            }
        }
        if (shown) {
            int track = g_popup.track;
            popup_close(1);
            if (track) {
                g_popup.result = 0;
                g_popup.done = 1;
            }
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used && g_windows[i].menu == mi) {
            g_windows[i].menu = -1;
            g_windows[i].dirty = 1;
        }
    }
    g_menus[mi].used = 0;
    g_menus[mi].count = 0;
    return 1;
}

static int64_t win_track_popup_menu(compat_regs *r) {
    /* (hMenu, uFlags, x, y, nReserved, hWnd, lpRect)。
     * x/y はサーフェス座標として受ける。 */
    int mi = menu_index(r->rcx);
    if (mi < 0) {
        g_last_error = 1409;
        return 0;
    }
    int wi = win_index(stack_arg(r, 6));
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    if (g_popup.open || g_menus[mi].count == 0) {
        g_last_error = 87;
        return 0;
    }
    /* 段階 15: 未測定のオーナードロー項目があれば、
     * ポップアップを開く前に測定連鎖を届ける (寸法が
     * ポップアップの形状を決めるため)。連鎖の完了で
     * PE_CALL_MENU_MEASURE の戻り処理が開く。 */
    g_mm_track_menu = mi;
    g_mm_track_x = (int32_t)(uint32_t)r->r8;
    g_mm_track_y = (int32_t)(uint32_t)r->r9;
    g_mm_track_flags = (uint32_t)r->rdx;
    if (menu_measure_start(wi, 0, 1)) {
        /* 連鎖の完了は POPUPMENU へ遷移し、RET では
         * 戻らない。ランナーに枠を積ませないよう
         * CALL_AGAIN に直す (積むと、完了しても
         * 消費されない枠が残り、後の RET が古い
         * フレームを再開してしまう)。待ち本人の
         * フレームはランナーが連鎖開始時に保存する
         * (pe_gui_chain_modal)。 */
        g_yield = PE_GUI_Y_CALL_AGAIN;
        gui_yield_pending = 1;
        return 0; /* yield 中 */
    }
    g_popup.owner = wi;
    g_popup.bar_win = -1;
    g_popup.bar_item = -1;
    g_popup.track = 1;
    g_popup.track_flags = (uint32_t)r->rdx;
    g_popup.done = 0;
    g_popup.result = 0;
    popup_open_level(0, mi, (int32_t)(uint32_t)r->r8,
                     (int32_t)(uint32_t)r->r9);
    g_yield = PE_GUI_Y_POPUPMENU;
    gui_yield_pending = 1;
    return 0; /* yield 中: 結果は final で入る */
}

/* GetOpenFileNameA / GetSaveFileNameA (段階 5)。
 * OPENFILENAMEA (64 ビット) を読み、ホスト実装の
 * モーダルダイアログを開く (yield)。フック (lpfnHook)
 * とテンプレートは未対応で、その場合は失敗を返す。 */
static int64_t win_get_open_file_name(compat_regs *r, int save) {
    uint64_t p = r->rcx;
    if (!compat_ptr_ok(p, 108)) {
        g_last_error = 998;
        return 0;
    }
    const uint8_t *q = (const uint8_t *)(uintptr_t)p;
    uint32_t lsize = *(const uint32_t *)(q + 0);
    if (lsize < 108) {
        g_last_error = 87;
        return 0;
    }
    uint64_t file_ptr = *(const uint64_t *)(q + 48);
    uint32_t maxfile = *(const uint32_t *)(q + 56);
    uint64_t filter_ptr = *(const uint64_t *)(q + 24);
    uint32_t fidx = *(const uint32_t *)(q + 44);
    uint64_t initdir_ptr = *(const uint64_t *)(q + 80);
    uint64_t title_ptr = *(const uint64_t *)(q + 88);
    uint64_t hook = 0;
    uint64_t defext_ptr = 0;
    if (lsize >= 120 && compat_ptr_ok(p, 120)) {
        defext_ptr = *(const uint64_t *)(q + 112);
    }
    if (lsize >= 136 && compat_ptr_ok(p, 136)) {
        hook = *(const uint64_t *)(q + 128);
    }
    if (hook != 0) {
        g_last_error = 87; /* フックは未対応 */
        return 0;
    }
    if (file_ptr == 0 || maxfile < 2 ||
        !compat_ptr_ok(file_ptr, 1)) {
        g_last_error = 998;
        return 0;
    }
    if (g_filedlg.active) {
        g_last_error = 87;
        return 0;
    }
    pe_filedlg *d = &g_filedlg;
    memset(d, 0, sizeof(*d));
    d->save = save;
    d->ofn_ptr = p;
    d->file_ptr = file_ptr;
    d->file_cap = maxfile;
    /* Flags (+96) は段階 11 から読む。複数選択は
     * 開く側だけ (保存は常に単一選択)。 */
    d->flags = *(const uint32_t *)(q + 96);
    d->multi = (!save &&
                (d->flags & OFN_ALLOWMULTISELECT) != 0)
                   ? 1
                   : 0;
    g_cdlg_err = 0;
    /* フィルタ: 説明とパターンの組から nFilterIndex
     * 番目のパターンを取る (';' 区切りは先頭だけ)。 */
    memcpy(d->pattern, "*.*", 4);
    if (filter_ptr != 0) {
        if (fidx < 1) {
            fidx = 1;
        }
        uint64_t cur = filter_ptr;
        for (uint32_t pair = 1; pair <= 64; pair++) {
            char desc[64], pat[64];
            if (guest_copy_in_str(cur, desc, sizeof(desc)) != 0 ||
                desc[0] == '\0') {
                break;
            }
            cur += strlen(desc) + 1;
            if (guest_copy_in_str(cur, pat, sizeof(pat)) != 0) {
                break;
            }
            if (pair == fidx) {
                size_t pl2 = 0;
                while (pat[pl2] != '\0' && pat[pl2] != ';' &&
                       pl2 < sizeof(d->pattern) - 1) {
                    d->pattern[pl2] = pat[pl2];
                    pl2++;
                }
                d->pattern[pl2] = '\0';
                break;
            }
            cur += strlen(pat) + 1;
        }
    }
    /* 初期の名前とフォルダ。lpstrFile にパスが入って
     * いれば最後の '/' で分ける。lpstrInitialDir が
     * あればそちらを優先する。 */
    char init[192];
    init[0] = '\0';
    guest_copy_in_str(file_ptr, init, sizeof(init));
    char idir[128];
    idir[0] = '\0';
    if (initdir_ptr != 0) {
        guest_copy_in_str(initdir_ptr, idir, sizeof(idir));
    }
    const char *name_part = init;
    char dirbuf[128];
    dirbuf[0] = '\0';
    const char *slash = strrchr(init, '/');
    if (slash != NULL) {
        size_t dl2 = (size_t)(slash - init) + 1;
        if (dl2 < sizeof(dirbuf)) {
            memcpy(dirbuf, init, dl2);
            dirbuf[dl2] = '\0';
        }
        name_part = slash + 1;
    }
    const char *use_dir = (idir[0] != '\0') ? idir : dirbuf;
    size_t udl = strlen(use_dir);
    if (udl > 0 && udl + 2 <= sizeof(d->dir)) {
        memcpy(d->dir, use_dir, udl);
        if (d->dir[udl - 1] != '/') {
            d->dir[udl++] = '/';
        }
        d->dir[udl] = '\0';
        /* 実在する接頭辞でなければルートに戻す。 */
        int ok = 0;
        for (int i = 0;; i++) {
            const char *n = vfs_file_name(i);
            if (n == NULL) {
                break;
            }
            if (strncmp(n, d->dir, udl) == 0) {
                ok = 1;
                break;
            }
        }
        if (!ok) {
            d->dir[0] = '\0';
        }
    }
    size_t nnl = strlen(name_part);
    if (nnl >= sizeof(d->name)) {
        nnl = sizeof(d->name) - 1;
    }
    memcpy(d->name, name_part, nnl);
    d->name[nnl] = '\0';
    if (defext_ptr != 0) {
        char de[16];
        if (guest_copy_in_str(defext_ptr, de, sizeof(de)) == 0) {
            const char *s = (de[0] == '.') ? de + 1 : de;
            size_t el = strlen(s);
            if (el >= sizeof(d->defext)) {
                el = sizeof(d->defext) - 1;
            }
            memcpy(d->defext, s, el);
            d->defext[el] = '\0';
        }
    }
    if (title_ptr != 0 &&
        guest_copy_in_str(title_ptr, d->title,
                          sizeof(d->title)) == 0 &&
        d->title[0] != '\0') {
        /* そのまま使う */
    } else {
        memcpy(d->title, save ? "Save" : "Open", 5);
    }
    d->x = (COMPAT_FB_WIDTH - PE_FD_W) / 2;
    d->y = (COMPAT_FB_HEIGHT - PE_FD_H) / 2;
    d->active = 1;
    fd_build_listing();
    /* 初期の名前と一致するファイルを先に選んでおく。 */
    if (d->name[0] != '\0') {
        for (int i = 0; i < d->n_entries; i++) {
            if (!d->entries[i].is_dir &&
                strcmp(d->entries[i].name, d->name) == 0) {
                d->sel = i;
                if (i >= PE_FD_ROWS) {
                    d->top = i - PE_FD_ROWS + 1;
                }
                break;
            }
        }
    }
    fd_paint();
    g_yield = PE_GUI_Y_FILEDLG;
    gui_yield_pending = 1;
    return 0; /* yield 中: 結果 (TRUE/FALSE) は final で入る */
}

static int64_t win_destroy_window(uint64_t hwnd, int from_def) {
    int wi = win_index(hwnd);
    if (wi < 0) {
        g_last_error = 1400; /* ERROR_INVALID_WINDOW_HANDLE */
        return 0;
    }
    if (g_windows[wi].ctrl != PE_CTRL_NONE) {
        /* コントロールに WndProc は無い: その場で消す。 */
        win_free(wi);
        return 1;
    }
    if (call_push(PE_CALL_DESTROY, g_windows[wi].wndproc, hwnd,
                  WM_DESTROY, 0, 0, from_def ? 0 : 1) != 0) {
        g_last_error = 87;
        return 0;
    }
    return 0; /* yield 中 */
}

static int64_t win_def_window_proc(compat_regs *r) {
    uint64_t hwnd = r->rcx;
    uint32_t msg = (uint32_t)r->rdx;
    int wi = win_index(hwnd);
    if (wi < 0) {
        return 0;
    }
    switch (msg) {
    case WM_NCCREATE:
        return 1;
    case WM_CLOSE:
        return win_destroy_window(hwnd, 1);
    case WM_PAINT: {
        /* 検証だけ行う (BeginPaint + EndPaint 相当)。 */
        pe_window *w = &g_windows[wi];
        w->dirty = 0;
        const compat_ext_io *e = gui_ext();
        if (e != NULL && e->fb_flush != NULL) {
            e->fb_flush();
        }
        ctrl_repaint_children(wi);
        menu_repaint_window(wi);
        return 0;
    }
    default:
        return 0;
    }
}

/* DefDlgProcA (段階 10): この層で正直に実装できる
 * 既定動作だけを行う。WM_INITDIALOG は TRUE を返す
 * (フォーカスはホストが WM_INITDIALOG の wParam の
 * 子へ既に移してあるので、実物の「TRUE ならその子へ
 * フォーカス」と一致する)。それ以外のメッセージは
 * FALSE (0) を返す: 実物の DefDlgProc は WM_COMMAND
 * の IDOK / IDCANCEL でも自動では閉じない (閉じるのは
 * アプリの EndDialog の仕事) ので、ここでも何もしない。
 * ダイアログでない窓へは 0。オーナードローの既定描画や
 * コントロールの色ブラシなど、この層に無い概念の既定
 * 処理は行わない (pe.h に明記)。 */
static int64_t win_def_dlg_proc(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0 || !g_windows[wi].is_dlg) {
        return 0;
    }
    if ((uint32_t)r->rdx == WM_INITDIALOG) {
        return 1;
    }
    return 0;
}

static int64_t win_begin_paint(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    pe_window *w = &g_windows[wi];
    int was_dirty = w->dirty;
    if (was_dirty) {
        gui_erase(w);
    }
    w->dirty = 0;
    w->painting = 1;
    if (r->rdx != 0) {
        /* PAINTSTRUCT (72 バイト)。 */
        if (!compat_ptr_ok(r->rdx, 72)) {
            g_last_error = 998;
            return 0;
        }
        uint8_t *q = (uint8_t *)(uintptr_t)r->rdx;
        memset(q, 0, 72);
        *(uint64_t *)(q + 0) = win_hdc(wi);
        *(uint32_t *)(q + 8) = was_dirty ? 1 : 0; /* fErase */
        if (was_dirty) {
            /* rcPaint は +12 (left/top は 0 で初期化済み)。 */
            *(int32_t *)(q + 20) = (int32_t)w->w; /* right */
            *(int32_t *)(q + 24) = (int32_t)w->h; /* bottom */
        }
    }
    return (int64_t)win_hdc(wi);
}

static int64_t win_translate_message(compat_regs *r) {
    uint64_t p = r->rcx;
    if (!compat_ptr_ok(p, 48)) {
        return 0;
    }
    const uint8_t *q = (const uint8_t *)(uintptr_t)p;
    uint64_t hwnd = *(const uint64_t *)(q + 0);
    uint32_t msg = *(const uint32_t *)(q + 8);
    uint64_t wp = *(const uint64_t *)(q + 16);
    if (msg != WM_KEYDOWN) {
        return 0;
    }
    /* 対の文字は取り出し時に保持したものを使う。無ければ
     * 仮想キーから引く (英数字は vk が文字コードに一致)。 */
    uint32_t ch = 0;
    if (wp == g_last_key_vk && g_last_key_ch != 0) {
        ch = g_last_key_ch;
    } else if ((wp >= 'A' && wp <= 'Z') ||
               (wp >= '0' && wp <= '9')) {
        ch = (uint32_t)wp;
    } else if (wp == 0x20) {
        ch = ' ';
    } else if (wp == 0x0D) {
        ch = '\r';
    }
    if (ch == 0) {
        return 0;
    }
    queue_push(hwnd, WM_CHAR, ch, *(const uint64_t *)(q + 24), 0);
    return 1;
}

/* ================================================================
 * 実用 API (27H2 段階 7): タイマー、クリップボード、
 * 窓の配置 (MoveWindow / SetWindowPos)
 * ================================================================ */

/* ---- タイマー ---- */

/* id が窓なしタイマーで使われているか。 */
static int timer_id_in_use(uint64_t id) {
    for (int i = 0; i < PE_MAX_TIMERS; i++) {
        if (g_timers[i].used && g_timers[i].win < 0 &&
            g_timers[i].id == id) {
            return 1;
        }
    }
    return 0;
}

static int64_t win_set_timer(compat_regs *r) {
    /* SetTimer(hwnd, id, elapse, proc)。窓タイマーは
     * WM_TIMER が窓へ届き、proc があれば DispatchMessage
     * が TIMERPROC を呼ぶ。窓なしは proc が必須で、ID は
     * 自動採番して返す (実物の仕様どおり)。 */
    int win = -1;
    if (r->rcx != 0) {
        win = win_index(r->rcx);
        if (win < 0) {
            g_last_error = 1400;
            return 0;
        }
    } else if (r->r9 == 0) {
        g_last_error = 87;
        return 0;
    }
    uint32_t elapse = (uint32_t)r->r8;
    if (elapse < 10) {
        elapse = 10; /* 実物の下限 (USER_TIMER_MINIMUM) */
    }
    uint32_t now = pe_now();
    uint64_t id = r->rdx;
    if (win >= 0 && id != 0) {
        /* 同じ窓の同じ ID は置き換える (実物と同じ)。 */
        for (int i = 0; i < PE_MAX_TIMERS; i++) {
            pe_timer *t = &g_timers[i];
            if (t->used && t->win == win && t->id == id) {
                t->elapse = elapse;
                t->proc = r->r9;
                t->next = now + elapse;
                return (int64_t)id;
            }
        }
    }
    if (win < 0 || id == 0) {
        /* 自動採番 (窓タイマーの ID 0 も含む)。 */
        do {
            id = ++g_timer_seq;
        } while (id == 0 || timer_id_in_use(id));
    }
    for (int i = 0; i < PE_MAX_TIMERS; i++) {
        pe_timer *t = &g_timers[i];
        if (!t->used) {
            t->used = 1;
            t->win = win;
            t->id = id;
            t->elapse = elapse;
            t->proc = r->r9;
            t->next = now + elapse;
            return (int64_t)id;
        }
    }
    g_last_error = 87;
    return 0;
}

static int64_t win_kill_timer(compat_regs *r) {
    /* KillTimer(hwnd, id)。窓なしは hwnd = 0 で ID を
     * 指定する。 */
    int win = -1;
    if (r->rcx != 0) {
        win = win_index(r->rcx);
        if (win < 0) {
            g_last_error = 1400;
            return 0;
        }
    }
    for (int i = 0; i < PE_MAX_TIMERS; i++) {
        pe_timer *t = &g_timers[i];
        if (t->used && t->win == win && t->id == r->rdx) {
            t->used = 0;
            return 1;
        }
    }
    return 0;
}

/* ---- クリップボード (CF_TEXT と CF_UNICODETEXT) ---- */

/* UTF-8 の 1 文字を読む。コードポイントを *cp へ、
 * 使ったバイト数を返す。不正な並びは '?' として
 * 1 バイト進む。 */
static int clip_utf8_decode(const char *s, uint32_t *cp) {
    const uint8_t *u = (const uint8_t *)s;
    if (u[0] < 0x80) {
        *cp = u[0];
        return 1;
    }
    int n;
    uint32_t v, minv;
    if ((u[0] & 0xE0) == 0xC0) {
        n = 2;
        v = u[0] & 0x1F;
        minv = 0x80;
    } else if ((u[0] & 0xF0) == 0xE0) {
        n = 3;
        v = u[0] & 0x0F;
        minv = 0x800;
    } else if ((u[0] & 0xF8) == 0xF0) {
        n = 4;
        v = u[0] & 0x07;
        minv = 0x10000;
    } else {
        *cp = '?';
        return 1;
    }
    for (int i = 1; i < n; i++) {
        if ((u[i] & 0xC0) != 0x80) {
            *cp = '?';
            return 1;
        }
        v = (v << 6) | (u[i] & 0x3F);
    }
    if (v < minv || v > 0x10FFFF ||
        (v >= 0xD800 && v <= 0xDFFF)) {
        *cp = '?';
        return 1;
    }
    *cp = v;
    return n;
}

/* コードポイントを UTF-8 へ書く。書いたバイト数を
 * 返す。範囲外とサロゲートは '?' になる。 */
static int clip_utf8_encode(uint32_t cp, char *out) {
    if (cp >= 0xD800 && cp <= 0xDFFF) {
        cp = '?';
    }
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp > 0x10FFFF) {
        cp = '?';
        out[0] = '?';
        return 1;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* ゲストの UTF-16LE 文字列 (終端 0x0000) を内部形式
 * (UTF-8) へ変換して out へ書く。サロゲート対は
 * 合成し、単独のサロゲートは '?' になる。out の
 * 容量 (終端込み) に収まらなければ -1。 */
static int clip_from_utf16(uint64_t ptr, char *out,
                           size_t cap) {
    size_t m = 0;
    for (size_t i = 0;; i++) {
        if (!compat_ptr_ok(ptr + 2 * i, 2)) {
            return -1;
        }
        uint16_t u = *(const uint16_t *)(uintptr_t)(ptr +
                                                    2 * i);
        if (u == 0) {
            break;
        }
        uint32_t cp = u;
        if (u >= 0xD800 && u <= 0xDBFF) {
            /* 上位サロゲート: 下位が続けば合成する。 */
            if (!compat_ptr_ok(ptr + 2 * (i + 1), 2)) {
                return -1;
            }
            uint16_t lo = *(const uint16_t *)(uintptr_t)(
                ptr + 2 * (i + 1));
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000u +
                     (((uint32_t)u - 0xD800u) << 10) +
                     ((uint32_t)lo - 0xDC00u);
                i++;
            } else {
                cp = '?';
            }
        } else if (u >= 0xDC00 && u <= 0xDFFF) {
            cp = '?';
        }
        char enc[4];
        int en = clip_utf8_encode(cp, enc);
        if (m + (size_t)en + 1 > cap) {
            return -1;
        }
        memcpy(out + m, enc, (size_t)en);
        m += (size_t)en;
    }
    out[m] = '\0';
    return 0;
}

/* 内部形式 (UTF-8) を UTF-16LE へ変換し、単位数
 * (終端を含まない) を返す。out には終端 0 も書く。 */
static size_t clip_to_utf16(const char *s, uint16_t *out,
                            size_t cap_units) {
    size_t n = 0;
    const char *p = s;
    while (*p != '\0') {
        uint32_t cp;
        int used = clip_utf8_decode(p, &cp);
        p += used;
        if (cp < 0x10000) {
            if (n + 2 > cap_units) {
                break;
            }
            out[n++] = (uint16_t)cp;
        } else {
            if (n + 3 > cap_units) {
                break;
            }
            out[n++] = (uint16_t)(0xD800 +
                                  ((cp - 0x10000) >> 10));
            out[n++] = (uint16_t)(0xDC00 +
                                  ((cp - 0x10000) & 0x3FF));
        }
    }
    out[n] = 0;
    return n;
}

static int64_t win_open_clipboard(compat_regs *r) {
    if (g_clip_open) {
        g_last_error = 5; /* 既に開かれている */
        return 0;
    }
    g_clip_open = 1;
    g_clip_owner = (r->rcx != 0) ? win_index(r->rcx) : -1;
    return 1;
}

static int64_t win_close_clipboard(void) {
    if (!g_clip_open) {
        return 0;
    }
    g_clip_open = 0;
    g_clip_owner = -1;
    return 1;
}

static int64_t win_empty_clipboard(void) {
    if (!g_clip_open) {
        g_last_error = 87;
        return 0;
    }
    g_clip_has = 0;
    g_clip_text[0] = '\0';
    g_clip_dib_len = 0;
    g_clip_dib_fmt = 0;
    g_clip_bmp_len = 0;
    g_clip_has_bmp = 0;
    return 1;
}

/* DIB の全体長をヘッダから割り出す (段階 15)。
 * want は CF_DIB (biSize >= 40 を要求) か CF_DIBV5
 * (biSize == 124 を要求)。パレットは biClrUsed
 * (0 ならビット深度からの既定数)、画像は
 * biSizeImage (0 なら行ストライド x 高さで計算)。
 * 圧縮は BI_RGB (0) と BI_BITFIELDS (3) だけを
 * 受け、3 のマスク 12 バイトは 40 バイトヘッダの
 * ときだけヘッダの後ろに数える (大きいヘッダでは
 * マスクはヘッダの中にある)。成功したら 0。 */
static int clip_dib_measure(uint64_t ptr, uint32_t want,
                            size_t *out_len) {
    if (!compat_ptr_ok(ptr, 40)) {
        return -1;
    }
    const uint8_t *q = (const uint8_t *)(uintptr_t)ptr;
    uint32_t bisize = *(const uint32_t *)(q + 0);
    if (want == CF_DIBV5) {
        if (bisize != 124) {
            return -1;
        }
    } else if (bisize < 40) {
        return -1;
    }
    if (!compat_ptr_ok(ptr, bisize)) {
        return -1;
    }
    int32_t wdt = *(const int32_t *)(q + 4);
    int32_t hgt = *(const int32_t *)(q + 8);
    uint16_t planes = *(const uint16_t *)(q + 12);
    uint16_t bits = *(const uint16_t *)(q + 14);
    uint32_t comp = *(const uint32_t *)(q + 16);
    uint32_t sizeimg = *(const uint32_t *)(q + 20);
    uint32_t clrused = *(const uint32_t *)(q + 32);
    if (planes != 1 || wdt <= 0 || hgt == 0) {
        return -1;
    }
    if (bits != 1 && bits != 4 && bits != 8 &&
        bits != 16 && bits != 24 && bits != 32) {
        return -1;
    }
    if (comp != 0 && comp != 3) {
        return -1;
    }
    uint32_t pal = clrused;
    if (pal == 0 && bits <= 8) {
        pal = 1u << bits;
    }
    if (pal > 256) {
        return -1;
    }
    uint64_t masks = (comp == 3 && bisize == 40) ? 12 : 0;
    uint64_t img = sizeimg;
    if (img == 0) {
        uint64_t stride =
            (((uint64_t)(uint32_t)wdt * bits + 31) / 32) * 4;
        uint64_t rows = (hgt < 0)
                            ? (uint64_t)(-(int64_t)hgt)
                            : (uint64_t)hgt;
        img = stride * rows;
    }
    uint64_t total = (uint64_t)bisize + masks +
                     (uint64_t)pal * 4 + img;
    if (total > PE_CLIP_DIB_CAP ||
        !compat_ptr_ok(ptr, (size_t)total)) {
        return -1;
    }
    *out_len = (size_t)total;
    return 0;
}

/* CF_DIB として取り出せる状態か: CF_DIB のまま保持
 * されているか、CF_DIBV5 から変換できる (圧縮が
 * BI_RGB で、マスクの付け替えが要らない) とき。
 * 段階 16: CF_BITMAP だけが保持されている場合も、
 * 変換できるビット深度 (1/16/24/32) なら取り出せる。 */
static int clip_dib_available(void) {
    if (g_clip_dib_fmt == CF_DIB) {
        return 1;
    }
    if (g_clip_dib_fmt == CF_DIBV5) {
        return *(const uint32_t *)(g_clip_dib + 16) == 0;
    }
    if (g_clip_has_bmp) {
        uint16_t bpp =
            *(const uint16_t *)(g_clip_bmp + 18);
        return bpp == 1 || bpp == 16 || bpp == 24 ||
               bpp == 32;
    }
    return 0;
}

/* CF_BITMAP のヘッダ (32 バイト) を検証する (段階 16)。
 * bmType = 0、bmPlanes = 1、ビット深度は
 * 1/4/8/16/24/32、bmWidthBytes は 2 バイト境界か
 * 4 バイト境界の行ストライドのどちらか (この層が
 * DIB から合成するときは 4 バイト境界になるため、
 * 両方を受ける)。bmBits の指すビット列
 * (bmWidthBytes x bmHeight) が読めることも確認する。
 * 成功したら 0 で、全体長とビット列のポインタを返す。 */
static int clip_bmp_measure(uint64_t ptr, size_t *out_len,
                            uint64_t *out_bits) {
    if (!compat_ptr_ok(ptr, PE_CLIP_BMP_HDR)) {
        return -1;
    }
    const uint8_t *q = (const uint8_t *)(uintptr_t)ptr;
    int32_t type = *(const int32_t *)(q + 0);
    int32_t wdt = *(const int32_t *)(q + 4);
    int32_t hgt = *(const int32_t *)(q + 8);
    int32_t wb = *(const int32_t *)(q + 12);
    uint16_t planes = *(const uint16_t *)(q + 16);
    uint16_t bpp = *(const uint16_t *)(q + 18);
    uint64_t bits = *(const uint64_t *)(q + 24);
    if (type != 0 || planes != 1) {
        return -1;
    }
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 &&
        bpp != 24 && bpp != 32) {
        return -1;
    }
    if (wdt < 1 || hgt < 1 || wb < 1) {
        return -1;
    }
    int64_t wb2 = (((int64_t)wdt * bpp + 15) / 16) * 2;
    int64_t wb4 = (((int64_t)wdt * bpp + 31) / 32) * 4;
    if (wb != wb2 && wb != wb4) {
        return -1;
    }
    uint64_t total_bits = (uint64_t)(uint32_t)wb *
                          (uint64_t)(uint32_t)hgt;
    if (total_bits > PE_CLIP_DIB_CAP - PE_CLIP_BMP_HDR) {
        return -1;
    }
    if (!compat_ptr_ok(bits, (size_t)total_bits)) {
        return -1;
    }
    *out_len = PE_CLIP_BMP_HDR + (size_t)total_bits;
    *out_bits = bits;
    return 0;
}

/* CF_BITMAP として取り出せる状態か: そのまま保持
 * されているか、保持中の DIB から合成できる
 * (パレットは落とす。全深度で可能) とき。 */
static int clip_bmp_available(void) {
    if (g_clip_has_bmp) {
        return 1;
    }
    if (g_clip_dib_len == 0) {
        return 0;
    }
    if (g_clip_dib_fmt == CF_DIB) {
        return 1;
    }
    if (g_clip_dib_fmt == CF_DIBV5) {
        return *(const uint32_t *)(g_clip_dib + 16) == 0;
    }
    return 0;
}

/* 保持中の DIB について、ビット列の範囲を割り出す
 * (段階 16、BITMAP への合成用)。成功したら 0。 */
static int clip_dib_bits_span(const uint8_t *q,
                              size_t total, int32_t *w_out,
                              int32_t *h_out,
                              uint16_t *bpp_out,
                              size_t *off_out,
                              size_t *len_out) {
    uint32_t bisize = *(const uint32_t *)(q + 0);
    uint32_t comp = *(const uint32_t *)(q + 16);
    uint32_t clrused = *(const uint32_t *)(q + 32);
    uint16_t bits = *(const uint16_t *)(q + 14);
    uint32_t pal = clrused;
    if (pal == 0 && bits <= 8) {
        pal = 1u << bits;
    }
    size_t off = (size_t)bisize +
                 ((comp == 3 && bisize == 40) ? 12 : 0) +
                 (size_t)pal * 4;
    if (off > total) {
        return -1;
    }
    *w_out = *(const int32_t *)(q + 4);
    *h_out = *(const int32_t *)(q + 8);
    *bpp_out = bits;
    *off_out = off;
    *len_out = total - off;
    return 0;
}

static int64_t win_set_clipboard_data(compat_regs *r) {
    /* SetClipboardData(format, hMem)。この層では
     * hMem をゲストの文字列へのポインタとして扱う
     * (ヒープのポインタがそのままハンドルになる
     * 既存の流儀)。中身はホスト側へ写すので、ゲストが
     * 元の文字列を書き換えても内容は変わらない。
     * CF_UNICODETEXT の入力は UTF-16LE で、内部形式
     * (UTF-8) へ変換して保持する (段階 12)。 */
    uint32_t fmt = (uint32_t)r->rcx;
    if (fmt != CF_TEXT && fmt != CF_UNICODETEXT &&
        fmt != CF_DIB && fmt != CF_DIBV5 &&
        fmt != CF_BITMAP) {
        /* それ以外の形式 (CF_METAFILEPICT 等) は
         * 未対応のまま。 */
        g_last_error = 87;
        return 0;
    }
    if (!g_clip_open) {
        g_last_error = 87;
        return 0;
    }
    if (r->rdx == 0) {
        /* NULL ハンドル (遅延描画) は未対応。 */
        g_last_error = 87;
        return 0;
    }
    if (fmt == CF_BITMAP) {
        /* CF_BITMAP (段階 16): この層のバイト表現
         * (32 バイトヘッダ + ビット列) を検証して
         * 丸ごと保持する。ヘッダ不正・上限超過は
         * エラー 87 で可視に失敗する。 */
        size_t len;
        uint64_t bits;
        if (clip_bmp_measure(r->rdx, &len, &bits) != 0) {
            g_last_error = 87;
            return 0;
        }
        memcpy(g_clip_bmp,
               (const void *)(uintptr_t)r->rdx,
               PE_CLIP_BMP_HDR);
        memcpy(g_clip_bmp + PE_CLIP_BMP_HDR,
               (const void *)(uintptr_t)bits,
               len - PE_CLIP_BMP_HDR);
        g_clip_bmp_len = len;
        g_clip_has_bmp = 1;
        return (int64_t)r->rdx;
    }
    if (fmt == CF_DIB || fmt == CF_DIBV5) {
        /* DIB はバイト列として検証して丸ごと保持
         * する (段階 15)。ヘッダ不正・上限超過は
         * エラー 87 で可視に失敗する。 */
        size_t len;
        if (clip_dib_measure(r->rdx, fmt, &len) != 0) {
            g_last_error = 87;
            return 0;
        }
        memcpy(g_clip_dib, (const void *)(uintptr_t)r->rdx,
               len);
        g_clip_dib_len = len;
        g_clip_dib_fmt = fmt;
        return (int64_t)r->rdx;
    }
    if (fmt == CF_UNICODETEXT) {
        char tmp[PE_CLIP_CAP];
        if (clip_from_utf16(r->rdx, tmp, sizeof(tmp)) !=
            0) {
            /* 上限を超える・読めない文字列は失敗。 */
            g_last_error = 87;
            return 0;
        }
        memcpy(g_clip_text, tmp, strlen(tmp) + 1);
    } else if (guest_copy_in_str(r->rdx, g_clip_text,
                                 sizeof(g_clip_text)) != 0) {
        /* 上限 (1023 文字) を超える文字列は失敗させる。 */
        g_last_error = 87;
        return 0;
    }
    g_clip_has = 1;
    return (int64_t)r->rdx;
}

static int64_t win_get_clipboard_data(compat_regs *r) {
    /* GetClipboardData(format)。返すのは呼び出しの
     * たびにゲストヒープへ写した新しいコピー。
     * CF_UNICODETEXT では内部形式から UTF-16LE へ
     * 変換して返す (段階 12)。どちらの形式で入れて
     * も、どちらの形式でも取り出せる。 */
    uint32_t fmt = (uint32_t)r->rcx;
    if (fmt == CF_BITMAP) {
        /* CF_BITMAP の取得 (段階 16)。そのまま保持
         * されていれば写して返す (bmBits はコピーの
         * ビット列を指すよう付け替える)。DIB だけが
         * 保持されている場合は BITMAP へ合成する:
         * パレットは落とし、ビット列は保持中の並び
         * のまま、bmWidthBytes は DIB の行ストライド
         * (4 バイト境界) になる。 */
        if (g_clip_has_bmp) {
            uint64_t p = heap_alloc(g_clip_bmp_len);
            if (p == 0 ||
                !compat_ptr_ok(p, g_clip_bmp_len)) {
                g_last_error = 8;
                return 0;
            }
            memcpy((void *)(uintptr_t)p, g_clip_bmp,
                   g_clip_bmp_len);
            *(uint64_t *)((uint8_t *)(uintptr_t)p + 24) =
                p + PE_CLIP_BMP_HDR;
            return (int64_t)p;
        }
        if (g_clip_dib_len > 0 && clip_bmp_available()) {
            int32_t wdt, hgt;
            uint16_t bpp;
            size_t off, blen;
            if (clip_dib_bits_span(g_clip_dib,
                                   g_clip_dib_len, &wdt,
                                   &hgt, &bpp, &off,
                                   &blen) == 0) {
                int32_t rows = (hgt < 0) ? -hgt : hgt;
                uint64_t stride =
                    (((uint64_t)(uint32_t)wdt * bpp +
                      31) /
                     32) *
                    4;
                if (rows > 0 &&
                    blen >= stride * (uint64_t)rows) {
                    size_t img =
                        (size_t)(stride * (uint64_t)rows);
                    size_t out_len =
                        PE_CLIP_BMP_HDR + img;
                    uint64_t p = heap_alloc(out_len);
                    if (p == 0 ||
                        !compat_ptr_ok(p, out_len)) {
                        g_last_error = 8;
                        return 0;
                    }
                    uint8_t *d =
                        (uint8_t *)(uintptr_t)p;
                    memset(d, 0, PE_CLIP_BMP_HDR);
                    *(int32_t *)(d + 4) = wdt;
                    *(int32_t *)(d + 8) = rows;
                    *(int32_t *)(d + 12) =
                        (int32_t)stride;
                    *(uint16_t *)(d + 16) = 1;
                    *(uint16_t *)(d + 18) = bpp;
                    *(uint64_t *)(d + 24) =
                        p + PE_CLIP_BMP_HDR;
                    memcpy(d + PE_CLIP_BMP_HDR,
                           g_clip_dib + off, img);
                    return (int64_t)p;
                }
            }
        }
        return 0;
    }
    if (fmt == CF_DIB || fmt == CF_DIBV5) {
        /* DIB の取得 (段階 15)。保持した形式そのまま
         * なら丸ごと写す。CF_DIBV5 で保持したものを
         * CF_DIB で取る場合は、40 バイトヘッダ +
         * パレット + ビット列へ組み替える本物の変換
         * を行う (圧縮が BI_RGB のときだけ。マスクの
         * 付け替えが要る BI_BITFIELDS は変換しない)。
         * 逆向き (DIB → DIBV5) の合成はしない。 */
        if (fmt == CF_DIBV5) {
            if (g_clip_dib_fmt != CF_DIBV5) {
                return 0;
            }
            uint64_t p = heap_alloc(g_clip_dib_len);
            if (p == 0 ||
                !compat_ptr_ok(p, g_clip_dib_len)) {
                g_last_error = 8;
                return 0;
            }
            memcpy((void *)(uintptr_t)p, g_clip_dib,
                   g_clip_dib_len);
            return (int64_t)p;
        }
        if (g_clip_dib_fmt == CF_DIB) {
            uint64_t p = heap_alloc(g_clip_dib_len);
            if (p == 0 ||
                !compat_ptr_ok(p, g_clip_dib_len)) {
                g_last_error = 8;
                return 0;
            }
            memcpy((void *)(uintptr_t)p, g_clip_dib,
                   g_clip_dib_len);
            return (int64_t)p;
        }
        if (g_clip_dib_fmt == CF_DIBV5) {
            if (*(const uint32_t *)(g_clip_dib + 16) != 0) {
                return 0; /* BI_RGB 以外は変換しない */
            }
            uint32_t clrused =
                *(const uint32_t *)(g_clip_dib + 32);
            uint16_t bits =
                *(const uint16_t *)(g_clip_dib + 14);
            uint32_t pal = clrused;
            if (pal == 0 && bits <= 8) {
                pal = 1u << bits;
            }
            size_t pal_bytes = (size_t)pal * 4;
            size_t bits_off = 124 + pal_bytes;
            if (bits_off > g_clip_dib_len) {
                return 0;
            }
            size_t out_len = 40 + pal_bytes +
                             (g_clip_dib_len - bits_off);
            uint64_t p = heap_alloc(out_len);
            if (p == 0 || !compat_ptr_ok(p, out_len)) {
                g_last_error = 8;
                return 0;
            }
            uint8_t *d = (uint8_t *)(uintptr_t)p;
            memcpy(d, g_clip_dib, 40);
            *(uint32_t *)(d + 0) = 40; /* biSize */
            memcpy(d + 40, g_clip_dib + 124, pal_bytes);
            memcpy(d + 40 + pal_bytes,
                   g_clip_dib + bits_off,
                   g_clip_dib_len - bits_off);
            return (int64_t)p;
        }
        if (fmt == CF_DIB && g_clip_has_bmp) {
            /* BITMAP から DIB への合成 (段階 16)。
             * 行を 4 バイト境界のストライドへ詰め直す。
             * パレットは 1bpp の黒/白だけを定義し、
             * 4/8bpp はパレットが無いため合成しない
             * (CF_BITMAP としては取り出せる)。 */
            int32_t wdt =
                *(const int32_t *)(g_clip_bmp + 4);
            int32_t hgt =
                *(const int32_t *)(g_clip_bmp + 8);
            int32_t wb =
                *(const int32_t *)(g_clip_bmp + 12);
            uint16_t bpp =
                *(const uint16_t *)(g_clip_bmp + 18);
            if (bpp == 1 || bpp == 16 || bpp == 24 ||
                bpp == 32) {
                uint64_t stride =
                    (((uint64_t)(uint32_t)wdt * bpp +
                      31) /
                     32) *
                    4;
                size_t pal = (bpp == 1) ? 8 : 0;
                size_t img =
                    (size_t)(stride * (uint64_t)hgt);
                size_t out_len = 40 + pal + img;
                uint64_t p = heap_alloc(out_len);
                if (p == 0 ||
                    !compat_ptr_ok(p, out_len)) {
                    g_last_error = 8;
                    return 0;
                }
                uint8_t *d = (uint8_t *)(uintptr_t)p;
                memset(d, 0, 40);
                *(uint32_t *)(d + 0) = 40;
                *(int32_t *)(d + 4) = wdt;
                *(int32_t *)(d + 8) = hgt;
                *(uint16_t *)(d + 12) = 1;
                *(uint16_t *)(d + 14) = bpp;
                *(uint32_t *)(d + 20) = (uint32_t)img;
                if (bpp == 1) {
                    /* パレット: 0 = 黒、1 = 白 (BGRA)。 */
                    d[44] = 255;
                    d[45] = 255;
                    d[46] = 255;
                    d[47] = 0;
                }
                for (int32_t row = 0; row < hgt; row++) {
                    size_t cpy =
                        ((size_t)wb < (size_t)stride)
                            ? (size_t)wb
                            : (size_t)stride;
                    memcpy(d + 40 + pal +
                               (size_t)row * (size_t)stride,
                           g_clip_bmp + PE_CLIP_BMP_HDR +
                               (size_t)row * (size_t)wb,
                           cpy);
                }
                return (int64_t)p;
            }
        }
        return 0;
    }
    if (!g_clip_has ||
        (fmt != CF_TEXT && fmt != CF_UNICODETEXT)) {
        return 0;
    }
    if (fmt == CF_UNICODETEXT) {
        size_t units = clip_to_utf16(g_clip_text,
                                     g_clip_u16,
                                     PE_CLIP_CAP + 1);
        size_t bytes = (units + 1) * 2;
        uint64_t p = heap_alloc(bytes);
        if (p == 0 || !compat_ptr_ok(p, bytes)) {
            g_last_error = 8;
            return 0;
        }
        memcpy((void *)(uintptr_t)p, g_clip_u16, bytes);
        return (int64_t)p;
    }
    size_t n = strlen(g_clip_text);
    uint64_t p = heap_alloc(n + 1);
    if (p == 0 || !compat_ptr_ok(p, n + 1)) {
        g_last_error = 8;
        return 0;
    }
    memcpy((void *)(uintptr_t)p, g_clip_text, n + 1);
    return (int64_t)p;
}

static int64_t win_is_clipboard_format_available(
    compat_regs *r) {
    /* 変換を提供するので、内容があれば両形式とも
     * 利用可能と答える (段階 12)。DIB は段階 15:
     * CF_DIB は変換できる場合も含めて答え、
     * CF_DIBV5 は V5 のまま保持されているときだけ。 */
    uint32_t fmt = (uint32_t)r->rcx;
    if (fmt == CF_TEXT || fmt == CF_UNICODETEXT) {
        return g_clip_has ? 1 : 0;
    }
    if (fmt == CF_BITMAP) {
        return clip_bmp_available();
    }
    if (fmt == CF_DIB) {
        return clip_dib_available();
    }
    if (fmt == CF_DIBV5) {
        return (g_clip_dib_fmt == CF_DIBV5) ? 1 : 0;
    }
    return 0;
}

static int64_t win_enum_clipboard_formats(compat_regs *r) {
    /* EnumClipboardFormats (段階 15): 引数の形式の
     * 次に利用可能な形式を返す (0 = 最初から)。
     * 列挙順は CF_TEXT、CF_BITMAP、CF_DIB、
     * CF_UNICODETEXT、CF_DIBV5 の固定順で、利用
     * 可能なものだけ (段階 16 で CF_BITMAP を追加。
     * 合成で取り出せる形式も列挙に現れる)。
     * 終端と未知の形式は 0。 */
    uint32_t avail[5];
    int n = 0;
    if (g_clip_has) {
        avail[n++] = CF_TEXT;
    }
    if (clip_bmp_available()) {
        avail[n++] = CF_BITMAP;
    }
    if (clip_dib_available()) {
        avail[n++] = CF_DIB;
    }
    if (g_clip_has) {
        avail[n++] = CF_UNICODETEXT;
    }
    if (g_clip_dib_fmt == CF_DIBV5) {
        avail[n++] = CF_DIBV5;
    }
    uint32_t cur = (uint32_t)r->rcx;
    if (cur == 0) {
        return (n > 0) ? (int64_t)avail[0] : 0;
    }
    for (int i = 0; i < n; i++) {
        if (avail[i] == cur) {
            return (i + 1 < n) ? (int64_t)avail[i + 1] : 0;
        }
    }
    return 0;
}

/* 窓の保持値の取得 (段階 15)。裏付けのある添字
 * (GWL_STYLE / GWL_EXSTYLE / GWL_ID /
 * GWL_HWNDPARENT) だけを実状態から返し、それ以外は
 * 0 + エラー 87 で可視に失敗する。SetWindowLongA は
 * 持たない: スタイルの実行時変更は有効/可視などの
 * 派生状態と食い違うため、推測の実装は入れない
 * (pe.h に明記)。 */
static int64_t win_get_window_long(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    pe_window *w = &g_windows[wi];
    switch ((int32_t)(uint32_t)r->rdx) {
    case GWL_STYLE:
        return (int64_t)(int32_t)w->style;
    case GWL_EXSTYLE:
        return (int64_t)(int32_t)w->ex_style;
    case GWL_ID:
        return (int64_t)(int32_t)(uint32_t)w->ctrl_id;
    case GWL_HWNDPARENT:
        return (w->parent >= 0)
                   ? (int64_t)win_hwnd(w->parent)
                   : 0;
    default:
        g_last_error = 87;
        return 0;
    }
}

static int64_t win_get_window_context_help_id(
    compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    return (int64_t)g_windows[wi].help_id;
}

static int64_t win_set_window_context_help_id(
    compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    g_windows[wi].help_id = (uint32_t)r->rdx;
    return 1;
}

/* ---- 窓の配置 ---- */

/* トップレベル窓を重なり順の位置 pos (0 = 一番奥) へ
 * 移す。 */
static void z_place(int slot, int pos) {
    int cur = z_pos_of(slot);
    if (cur < 0) {
        return;
    }
    if (pos < 0) {
        pos = 0;
    }
    if (pos >= g_z_len) {
        pos = g_z_len - 1;
    }
    if (cur == pos) {
        return;
    }
    z_remove(slot);
    if (pos >= g_z_len) {
        g_zorder[g_z_len++] = slot;
    } else {
        memmove(&g_zorder[pos + 1], &g_zorder[pos],
                (size_t)(g_z_len - pos) * sizeof(int));
        g_zorder[pos] = slot;
        g_z_len++;
    }
}

/* 子窓の系統 (自身と子孫) を塊として系統内の重なり
 * 順を並べ替える。mode: 1 = 一番手前、0 = 親の直後
 * (兄弟の中で一番奥)、2 = before の直後ろ。塊の内部
 * の相対順序は保ち、系統全体の seq を新しい連番へ
 * 振り直す。 */
static void subtree_z_place(int top, int slot, int mode,
                            int before) {
    int idx[PE_MAX_WINDOWS];
    int n = 0;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used && win_top_of(i) == top) {
            idx[n++] = i;
        }
    }
    for (int a = 0; a < n; a++) {
        for (int b = a + 1; b < n; b++) {
            if (g_windows[idx[b]].seq <
                g_windows[idx[a]].seq) {
                int tmp = idx[a];
                idx[a] = idx[b];
                idx[b] = tmp;
            }
        }
    }
    uint32_t parent_seq = (g_windows[slot].parent >= 0)
                              ? g_windows[g_windows[slot]
                                              .parent]
                                    .seq
                              : 0;
    uint32_t before_seq = (before >= 0)
                              ? g_windows[before].seq
                              : 0;
    int out[PE_MAX_WINDOWS];
    int m = 0;
    if (mode == 1) {
        for (int k = 0; k < n; k++) {
            if (!win_in_subtree(idx[k], slot)) {
                out[m++] = idx[k];
            }
        }
        for (int k = 0; k < n; k++) {
            if (win_in_subtree(idx[k], slot)) {
                out[m++] = idx[k];
            }
        }
    } else if (mode == 0) {
        for (int k = 0; k < n; k++) {
            if (!win_in_subtree(idx[k], slot) &&
                g_windows[idx[k]].seq <= parent_seq) {
                out[m++] = idx[k];
            }
        }
        for (int k = 0; k < n; k++) {
            if (win_in_subtree(idx[k], slot)) {
                out[m++] = idx[k];
            }
        }
        for (int k = 0; k < n; k++) {
            if (!win_in_subtree(idx[k], slot) &&
                g_windows[idx[k]].seq > parent_seq) {
                out[m++] = idx[k];
            }
        }
    } else {
        for (int k = 0; k < n; k++) {
            if (!win_in_subtree(idx[k], slot) &&
                g_windows[idx[k]].seq < before_seq) {
                out[m++] = idx[k];
            }
        }
        for (int k = 0; k < n; k++) {
            if (win_in_subtree(idx[k], slot)) {
                out[m++] = idx[k];
            }
        }
        for (int k = 0; k < n; k++) {
            if (!win_in_subtree(idx[k], slot) &&
                g_windows[idx[k]].seq >= before_seq) {
                out[m++] = idx[k];
            }
        }
    }
    for (int k = 0; k < m; k++) {
        g_windows[out[k]].seq = ++g_win_seq;
    }
}

/* 移動・サイズ変更の指定 (親からの相対座標と大きさ)
 * を、作成時と同じ規則で絶対座標へ直して切り取る。
 * 親 (トップレベルではサーフェス) の外に完全に出る
 * 指定は -1。 */
static int resolve_move_rect(int wi, int32_t x, int32_t y,
                             int32_t wdt, int32_t hgt,
                             int32_t *ax, int32_t *ay,
                             uint32_t *aw, uint32_t *ah) {
    pe_window *w = &g_windows[wi];
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (wdt < 1) {
        wdt = 1;
    }
    if (hgt < 1) {
        hgt = 1;
    }
    int32_t px = 0, py = 0;
    int32_t pw = COMPAT_FB_WIDTH, ph = COMPAT_FB_HEIGHT;
    if (w->parent >= 0) {
        pe_window *p = &g_windows[w->parent];
        px = p->x;
        py = p->y;
        pw = (int32_t)p->w;
        ph = (int32_t)p->h;
    }
    int32_t rx = px + x, ry = py + y;
    if (rx >= px + pw || ry >= py + ph) {
        return -1;
    }
    if (rx + wdt > px + pw) {
        wdt = px + pw - rx;
    }
    if (ry + hgt > py + ph) {
        hgt = py + ph - ry;
    }
    if (wdt < 1 || hgt < 1) {
        return -1;
    }
    *ax = rx;
    *ay = ry;
    *aw = (uint32_t)wdt;
    *ah = (uint32_t)hgt;
    return 0;
}

/* 窓を絶対座標の新しい矩形へ移す。子孫は一緒に付き、
 * 直下の子は新しい親矩形へ切り取り直す。repaint が
 * 真なら、旧位置の見えていた分を消し、露出した他窓
 * と自分たちを描き直させる。 */
static void win_move_resize(int slot, int32_t nx, int32_t ny,
                            uint32_t nw, uint32_t nh,
                            int repaint) {
    pe_window *w = &g_windows[slot];
    int32_t ox = w->x, oy = w->y;
    uint32_t ow = w->w, oh = w->h;
    if (ox == nx && oy == ny && ow == nw && oh == nh) {
        return;
    }
    int32_t dx = nx - ox, dy = ny - oy;
    if (repaint && w->visible) {
        fill_abs_clipped(ox, oy, ow, oh, 0x000000, slot);
    }
    w->x = nx;
    w->y = ny;
    w->w = nw;
    w->h = nh;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (i != slot && g_windows[i].used &&
            win_in_subtree(i, slot)) {
            g_windows[i].x += dx;
            g_windows[i].y += dy;
        }
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (!g_windows[i].used ||
            g_windows[i].parent != slot) {
            continue;
        }
        pe_window *c = &g_windows[i];
        if (c->x < nx + (int32_t)nw &&
            c->x + (int32_t)c->w > nx + (int32_t)nw) {
            c->w = (uint32_t)(nx + (int32_t)nw - c->x);
        }
        if (c->y < ny + (int32_t)nh &&
            c->y + (int32_t)c->h > ny + (int32_t)nh) {
            c->h = (uint32_t)(ny + (int32_t)nh - c->y);
        }
    }
    if (!repaint) {
        return;
    }
    damage_rect(ox, oy, ow, oh, slot);
    win_mark_dirty_tree(slot);
    if (w->ctrl != PE_CTRL_NONE) {
        ctrl_paint_slot(slot);
    }
    if (w->parent < 0 && w->menu >= 0) {
        menu_repaint_window(slot);
    }
}

static int64_t win_move_window(compat_regs *r) {
    /* MoveWindow(hwnd, x, y, w, h, repaint)。x/y は
     * 子窓では親からの相対座標。 */
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    int32_t ax, ay;
    uint32_t aw, ah;
    if (resolve_move_rect(wi, (int32_t)(uint32_t)r->rdx,
                          (int32_t)(uint32_t)r->r8,
                          (int32_t)(uint32_t)r->r9,
                          (int32_t)(uint32_t)stack_arg(r, 5),
                          &ax, &ay, &aw, &ah) != 0) {
        g_last_error = 87;
        return 0;
    }
    win_move_resize(wi, ax, ay, aw, ah,
                    stack_arg(r, 6) != 0);
    return 1;
}

/* SetWindowPos の z 順序変更 (段階 7、段階 16 で
 * 最前面バンドを実化)。トップレベル窓では:
 * HWND_TOPMOST は WS_EX_TOPMOST を立てて全体の
 * 一番手前へ、HWND_NOTOPMOST はビットを落として
 * 通常バンドの一番手前へ、HWND_TOP / HWND_BOTTOM
 * は所属バンド内の手前 / 奥へ動く。特定の窓の直後
 * への挿入は所属バンドの範囲に丸める (バンドを
 * 越えた位置には置けない)。アクティブ化はこの層
 * では行わない (SWP_NOACTIVATE の有無によらない)。
 * 子窓の並べ替えは従来どおり (バンドはトップ
 * レベルだけの概念)。 */
static void win_set_zorder(int wi, uint64_t after,
                           int repaint) {
    pe_window *w = &g_windows[wi];
    if (w->parent < 0) {
        if (after == PE_HWND_TOPMOST) {
            w->ex_style |= WS_EX_TOPMOST;
            if (z_pos_of(wi) != g_z_len - 1) {
                z_add_front(wi);
                if (repaint) {
                    win_mark_dirty_tree(wi);
                }
            }
        } else if (after == PE_HWND_NOTOPMOST) {
            w->ex_style &= ~WS_EX_TOPMOST;
            if (z_pos_of(wi) != z_band_hi(0) - 1) {
                z_add_front(wi);
                if (repaint) {
                    win_mark_dirty_tree(wi);
                    damage_rect(w->x, w->y, w->w, w->h,
                                wi);
                }
            }
        } else if (after == PE_HWND_TOP) {
            if (z_pos_of(wi) !=
                z_band_hi(win_topmost(wi)) - 1) {
                z_add_front(wi);
                if (repaint) {
                    win_mark_dirty_tree(wi);
                }
            }
        } else if (after == PE_HWND_BOTTOM) {
            if (z_pos_of(wi) !=
                z_band_lo(win_topmost(wi))) {
                z_place(wi, z_band_lo(win_topmost(wi)));
                if (repaint) {
                    damage_rect(w->x, w->y, w->w, w->h,
                                wi);
                }
            }
        } else {
            int ai = win_index(after);
            if (ai >= 0 && ai != wi &&
                g_windows[ai].parent < 0) {
                /* after の直後ろ (奥) へ入れる: 配列では
                 * after の位置へ差し込む。所属バンドの
                 * 範囲に丸める (段階 16)。 */
                int band = win_topmost(wi);
                z_remove(wi);
                int pos = z_pos_of(ai);
                if (pos < 0) {
                    z_add_front(wi);
                } else {
                    int lo = z_band_lo(band);
                    int hi = z_band_hi(band);
                    if (pos < lo) {
                        pos = lo;
                    }
                    if (pos > hi) {
                        pos = hi;
                    }
                    z_insert_at(wi, pos);
                }
                if (repaint) {
                    win_mark_dirty_tree(wi);
                    damage_rect(w->x, w->y, w->w, w->h,
                                wi);
                }
            }
        }
        return;
    }
    int top = win_top_of(wi);
    if (after == PE_HWND_TOP || after == PE_HWND_TOPMOST) {
        subtree_z_place(top, wi, 1, -1);
        if (repaint) {
            win_mark_dirty_tree(wi);
            if (w->ctrl != PE_CTRL_NONE) {
                ctrl_paint_slot(wi);
            }
        }
    } else if (after == PE_HWND_BOTTOM) {
        subtree_z_place(top, wi, 0, -1);
        if (repaint) {
            damage_rect(w->x, w->y, w->w, w->h, wi);
            win_mark_dirty_tree(wi);
        }
    } else if (after == PE_HWND_NOTOPMOST) {
        /* 並べ替えない。 */
    } else {
        int ai = win_index(after);
        if (ai >= 0 && ai != wi &&
            g_windows[ai].parent == w->parent) {
            subtree_z_place(top, wi, 2, ai);
            if (repaint) {
                damage_rect(w->x, w->y, w->w, w->h, wi);
                win_mark_dirty_tree(wi);
                if (w->ctrl != PE_CTRL_NONE) {
                    ctrl_paint_slot(wi);
                }
            }
        }
    }
}

static int64_t win_set_window_pos(compat_regs *r) {
    /* SetWindowPos(hwnd, after, x, y, cx, cy, flags)。
     * flags は第 7 引数 (スタック)。 */
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    uint32_t flags = (uint32_t)stack_arg(r, 7);
    pe_window *w = &g_windows[wi];
    int repaint = !(flags & SWP_NOREDRAW);
    if (flags & SWP_HIDEWINDOW) {
        if (w->visible) {
            if (repaint) {
                fill_abs_clipped(w->x, w->y, w->w, w->h,
                                 0x000000, wi);
                damage_rect(w->x, w->y, w->w, w->h, wi);
            }
            w->visible = 0;
        }
    } else if (flags & SWP_SHOWWINDOW) {
        if (!w->visible) {
            w->visible = 1;
            w->dirty = 1;
            if (w->ctrl != PE_CTRL_NONE) {
                ctrl_paint_slot(wi);
            }
        }
    }
    if (!(flags & SWP_NOZORDER)) {
        win_set_zorder(wi, r->rdx, repaint);
    }
    if (!(flags & SWP_NOMOVE) || !(flags & SWP_NOSIZE)) {
        int32_t x = (int32_t)(uint32_t)r->r8;
        int32_t y = (int32_t)(uint32_t)r->r9;
        int32_t cx = (int32_t)(uint32_t)stack_arg(r, 5);
        int32_t cy = (int32_t)(uint32_t)stack_arg(r, 6);
        if (flags & SWP_NOMOVE) {
            x = w->x;
            y = w->y;
            if (w->parent >= 0) {
                x -= g_windows[w->parent].x;
                y -= g_windows[w->parent].y;
            }
        }
        if (flags & SWP_NOSIZE) {
            cx = (int32_t)w->w;
            cy = (int32_t)w->h;
        }
        int32_t ax, ay;
        uint32_t aw, ah;
        if (resolve_move_rect(wi, x, y, cx, cy, &ax, &ay,
                              &aw, &ah) != 0) {
            g_last_error = 87;
            return 0;
        }
        win_move_resize(wi, ax, ay, aw, ah, repaint);
    }
    return 1;
}

/* ---- スクロールバー API・ダイアログ補助・有効化・
 * 小物 (段階 8) ----
 *
 * スクロールバー API はコントロール宛の SB_CTL だけを
 * 扱う。窓自体のスクロールバー (SB_HORZ / SB_VERT) は
 * この層に存在しないので、目に見える失敗 (0 + エラー
 * 87) を返す。 */

/* スクロールバー API の共通の宛先確認。対象外は -1。 */
static int sb_api_target(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return -1;
    }
    if (r->rdx != SB_CTL ||
        g_windows[wi].ctrl != PE_CTRL_SCROLLBAR) {
        g_last_error = 87;
        return -1;
    }
    return wi;
}

static int64_t win_set_scroll_range(compat_regs *r) {
    int wi = sb_api_target(r);
    if (wi < 0) {
        return 0;
    }
    sb_apply_range(wi, (int32_t)(uint32_t)r->r8,
                   (int32_t)(uint32_t)r->r9,
                   stack_arg(r, 5) != 0);
    return 1;
}

static int64_t win_get_scroll_range(compat_regs *r) {
    int wi = sb_api_target(r);
    if (wi < 0) {
        return 0;
    }
    if (guest_write_u32(r->r8,
                        (uint32_t)g_windows[wi].sb_min) != 0 ||
        guest_write_u32(r->r9,
                        (uint32_t)g_windows[wi].sb_max) != 0) {
        g_last_error = 998;
        return 0;
    }
    return 1;
}

static int64_t win_set_scroll_pos(compat_regs *r) {
    int wi = sb_api_target(r);
    if (wi < 0) {
        return 0;
    }
    return sb_apply_pos(wi, (int32_t)(uint32_t)r->r8,
                        r->r9 != 0);
}

static int64_t win_get_scroll_pos(compat_regs *r) {
    int wi = sb_api_target(r);
    if (wi < 0) {
        return 0;
    }
    return g_windows[wi].sb_pos;
}

static int64_t win_set_scroll_info(compat_regs *r) {
    int wi = sb_api_target(r);
    if (wi < 0) {
        return 0;
    }
    int rc = sb_set_info(wi, r->r8, r->r9 != 0);
    return (rc < 0) ? 0 : rc;
}

static int64_t win_get_scroll_info(compat_regs *r) {
    int wi = sb_api_target(r);
    if (wi < 0) {
        return 0;
    }
    return sb_get_info(wi, r->r8);
}

/* ダイアログ補助: ID で子コントロールを探す。直下の
 * 子を先に、次に子孫をたどる (段階 8)。 */
static int dlg_find_child(int parent_slot, uint64_t id,
                          int depth) {
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].parent == parent_slot &&
            g_windows[i].ctrl_id == id) {
            return i;
        }
    }
    if (depth <= 0) {
        return -1;
    }
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (g_windows[i].used &&
            g_windows[i].parent == parent_slot) {
            int f = dlg_find_child(i, id, depth - 1);
            if (f >= 0) {
                return f;
            }
        }
    }
    return -1;
}

static int dlg_target(compat_regs *r, int *parent_out) {
    int pi = win_index(r->rcx);
    if (pi < 0) {
        g_last_error = 1400;
        return -1;
    }
    int ci = dlg_find_child(pi, r->rdx, PE_MAX_WINDOWS);
    if (ci < 0) {
        g_last_error = 1168; /* ERROR_NOT_FOUND */
    }
    *parent_out = pi;
    return ci;
}

static int64_t win_get_dlg_item(compat_regs *r) {
    int pi;
    int ci = dlg_target(r, &pi);
    if (ci < 0) {
        return 0;
    }
    return (int64_t)win_hwnd(ci);
}

static int64_t win_set_dlg_item_text(compat_regs *r) {
    int pi;
    int ci = dlg_target(r, &pi);
    if (ci < 0) {
        return 0;
    }
    char text[512];
    if (guest_copy_in_str(r->r8, text, sizeof(text)) != 0) {
        g_last_error = 998;
        return 0;
    }
    pe_window *w = &g_windows[ci];
    edit_prog_set_snapshot(w);
    win_set_text(w, text);
    if (w->ctrl != PE_CTRL_NONE) {
        ctrl_paint_slot(ci);
    } else {
        w->dirty = 1;
    }
    return 1;
}

static int64_t win_get_dlg_item_text(compat_regs *r) {
    int pi;
    int ci = dlg_target(r, &pi);
    if (ci < 0) {
        return 0;
    }
    int32_t max = (int32_t)(uint32_t)r->r9;
    if (max <= 0 || !compat_ptr_ok(r->r8, (size_t)max)) {
        g_last_error = 998;
        return 0;
    }
    return (int64_t)win_copy_text_out(
        &g_windows[ci], (char *)(uintptr_t)r->r8,
        (size_t)max);
}

/* 10 進の数値を文字列化する (符号付きは負数対応)。 */
static void dlg_format_int(char *out, uint32_t v, int is_signed) {
    char tmp[16];
    int n = 0;
    int neg = 0;
    uint32_t mag = v;
    if (is_signed && (int32_t)v < 0) {
        neg = 1;
        mag = (uint32_t)(-(int64_t)(int32_t)v);
    }
    if (mag == 0) {
        tmp[n++] = '0';
    }
    while (mag > 0) {
        tmp[n++] = (char)('0' + (int)(mag % 10));
        mag /= 10;
    }
    int o = 0;
    if (neg) {
        out[o++] = '-';
    }
    while (n > 0) {
        out[o++] = tmp[--n];
    }
    out[o] = '\0';
}

static int64_t win_set_dlg_item_int(compat_regs *r) {
    int pi;
    int ci = dlg_target(r, &pi);
    if (ci < 0) {
        return 0;
    }
    char text[16];
    dlg_format_int(text, (uint32_t)r->r8, r->r9 != 0);
    pe_window *w = &g_windows[ci];
    edit_prog_set_snapshot(w);
    win_set_text(w, text);
    if (w->ctrl != PE_CTRL_NONE) {
        ctrl_paint_slot(ci);
    } else {
        w->dirty = 1;
    }
    return 1;
}

static int64_t win_get_dlg_item_int(compat_regs *r) {
    int pi;
    int ci = dlg_target(r, &pi);
    int ok = 0;
    int64_t result = 0;
    if (ci >= 0) {
        char text[128];
        win_copy_text_out(&g_windows[ci], text, sizeof(text));
        const char *p = text;
        while (*p == ' ' || *p == '\t') {
            p++;
        }
        int is_signed = (r->r9 != 0);
        int neg = 0;
        if (*p == '+' || (*p == '-' && is_signed)) {
            neg = (*p == '-');
            p++;
        }
        uint64_t limit = is_signed
                             ? (neg ? 2147483648ull
                                    : 2147483647ull)
                             : 4294967295ull;
        uint64_t acc = 0;
        int digits = 0;
        int over = 0;
        while (*p >= '0' && *p <= '9') {
            digits++;
            if (!over) {
                acc = acc * 10 + (uint64_t)(*p - '0');
                if (acc > limit) {
                    over = 1;
                }
            }
            p++;
        }
        if (digits > 0) {
            ok = 1;
            uint64_t val = over ? limit : acc;
            if (neg) {
                result = (int64_t)(int32_t)(-(int64_t)val);
            } else {
                result = (int64_t)(uint32_t)val;
            }
        }
    }
    if (r->r8 != 0) {
        if (guest_write_u32(r->r8, ok ? 1u : 0u) != 0) {
            g_last_error = 998;
            return 0;
        }
    }
    return result;
}

static int64_t win_enable_window(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    pe_window *w = &g_windows[wi];
    int was_disabled = !w->enabled;
    int en = (r->rdx != 0);
    if (w->enabled != en) {
        w->enabled = en;
        if (!en) {
            /* 押下中・ドラッグ中の対象が無効になったら
             * その状態を畳む。 */
            if (g_press_win == wi) {
                g_press_win = -1;
            }
            if (g_sb_drag == wi) {
                g_sb_drag = -1;
            }
        }
        if (w->ctrl != PE_CTRL_NONE) {
            ctrl_paint_slot(wi);
        }
    }
    /* 実物の戻り値: 以前無効だったら 0 以外。 */
    return was_disabled ? 1 : 0;
}

static int64_t win_is_window_enabled(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        return 0;
    }
    return win_chain_enabled(wi) ? 1 : 0;
}

static int64_t win_get_window_text_length(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    return (int64_t)win_text_len(&g_windows[wi]);
}

static int64_t win_is_window_visible(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        return 0;
    }
    return win_chain_visible(wi) ? 1 : 0;
}

static int64_t win_get_parent(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    int p = g_windows[wi].parent;
    return (p >= 0) ? (int64_t)win_hwnd(p) : 0;
}

/* GetWindow (段階 8): 重なり順はトップレベル窓では
 * g_zorder (末尾が手前)、子窓では作成連番 seq (大きい
 * 方が手前) で決める。所有窓と有効なポップアップは
 * この層に無いので GW_OWNER / GW_ENABLEDPOPUP は 0。 */
static int64_t win_get_window(compat_regs *r) {
    int wi = win_index(r->rcx);
    if (wi < 0) {
        g_last_error = 1400;
        return 0;
    }
    uint32_t cmd = (uint32_t)r->rdx;
    pe_window *w = &g_windows[wi];
    if (cmd == GW_CHILD) {
        int best = -1;
        for (int i = 0; i < PE_MAX_WINDOWS; i++) {
            if (g_windows[i].used &&
                g_windows[i].parent == wi &&
                (best < 0 ||
                 g_windows[i].seq > g_windows[best].seq)) {
                best = i;
            }
        }
        return (best >= 0) ? (int64_t)win_hwnd(best) : 0;
    }
    if (cmd == GW_OWNER || cmd == GW_ENABLEDPOPUP) {
        return 0;
    }
    if (cmd != GW_HWNDFIRST && cmd != GW_HWNDLAST &&
        cmd != GW_HWNDNEXT && cmd != GW_HWNDPREV) {
        g_last_error = 87;
        return 0;
    }
    if (w->parent < 0) {
        int pos = z_pos_of(wi);
        if (pos < 0) {
            return 0;
        }
        int t = -1;
        if (cmd == GW_HWNDFIRST) {
            t = g_zorder[g_z_len - 1];
        } else if (cmd == GW_HWNDLAST) {
            t = g_zorder[0];
        } else if (cmd == GW_HWNDNEXT) {
            t = (pos > 0) ? g_zorder[pos - 1] : -1;
        } else {
            t = (pos + 1 < g_z_len) ? g_zorder[pos + 1] : -1;
        }
        return (t >= 0) ? (int64_t)win_hwnd(t) : 0;
    }
    /* 子窓どうし: 同じ親の中で seq の前後をたどる。 */
    int best = -1;
    for (int i = 0; i < PE_MAX_WINDOWS; i++) {
        if (i == wi || !g_windows[i].used ||
            g_windows[i].parent != w->parent) {
            continue;
        }
        uint32_t s = g_windows[i].seq;
        if (cmd == GW_HWNDFIRST) {
            if (best < 0 || s > g_windows[best].seq) {
                best = i;
            }
        } else if (cmd == GW_HWNDLAST) {
            if (best < 0 || s < g_windows[best].seq) {
                best = i;
            }
        } else if (cmd == GW_HWNDNEXT) {
            if (s < w->seq &&
                (best < 0 || s > g_windows[best].seq)) {
                best = i;
            }
        } else { /* GW_HWNDPREV */
            if (s > w->seq &&
                (best < 0 || s < g_windows[best].seq)) {
                best = i;
            }
        }
    }
    if (cmd == GW_HWNDFIRST) {
        /* 自分自身が一番手前のこともある。 */
        if (best < 0 || w->seq > g_windows[best].seq) {
            best = wi;
        }
    } else if (cmd == GW_HWNDLAST) {
        if (best < 0 || w->seq < g_windows[best].seq) {
            best = wi;
        }
    }
    return (best >= 0) ? (int64_t)win_hwnd(best) : 0;
}

/* ---- GDI32 の実装 ---- */

static pe_window *gdi_dc(compat_regs *r, uint64_t *hdc_out) {
    *hdc_out = r->rcx;
    return dc_window(r->rcx);
}

/* 合成斜体 (段階 14): AA でまっすぐ描いた文字列を、
 * 行ごとに右へずらして戻すことで斜体を合成する。
 * ずらし量は最上行で約 px/4、最下行で 0 (整数演算
 * のみ)。背景と描画結果を画素フックで読み、合成
 * して blit で戻す。フックが揃わない・読み取りが
 * 失敗したら 0 を返し、呼び出し側は通常描画へ倒す
 * (斜体にならない代わりに文字は出る)。作業バッファ
 * は最大幅 (窓幅上限 640 + ずらし上限 16) x 最大
 * 高さ 64 で静的に取る。 */
#define PE_SHEAR_MAXW 656
static uint32_t g_shear_bg[PE_SHEAR_MAXW * 64];
static uint32_t g_shear_fg[PE_SHEAR_MAXW * 64];

static int text_out_shear(const compat_ext_io *e, int32_t ax,
                          int32_t ay, const char *buf,
                          uint32_t color, int32_t fpx,
                          int bold, int32_t tw) {
    int32_t sh0 = (fpx > 1) ? ((fpx - 1) * (fpx / 4)) / fpx
                            : 0;
    int32_t W = tw + sh0;
    int32_t H = fpx;
    if (W > PE_SHEAR_MAXW || H > 64 || W <= 0) {
        return 0;
    }
    if (ax + W > COMPAT_FB_WIDTH) {
        W = COMPAT_FB_WIDTH - ax;
    }
    if (W <= 0) {
        return 0;
    }
    for (int32_t ry = 0; ry < H; ry++) {
        for (int32_t cx = 0; cx < W; cx++) {
            if (e->fb_get_pixel((uint32_t)(ax + cx),
                                (uint32_t)(ay + ry),
                                &g_shear_bg[ry * W + cx]) !=
                0) {
                return 0;
            }
        }
    }
    if (e->fb_text_aa((uint32_t)ax, (uint32_t)ay, buf, color,
                      fpx, bold) != 0) {
        return 0;
    }
    for (int32_t ry = 0; ry < H; ry++) {
        for (int32_t cx = 0; cx < W; cx++) {
            if (e->fb_get_pixel((uint32_t)(ax + cx),
                                (uint32_t)(ay + ry),
                                &g_shear_fg[ry * W + cx]) !=
                0) {
                return 0;
            }
        }
    }
    for (int32_t ry = 0; ry < H; ry++) {
        int32_t sh = (fpx > 1)
                         ? ((fpx - 1 - ry) * (fpx / 4)) / fpx
                         : 0;
        for (int32_t cx = 0; cx < W; cx++) {
            uint32_t v = g_shear_bg[ry * W + cx];
            if (cx >= sh && cx - sh < tw) {
                v = g_shear_fg[ry * W + (cx - sh)];
            }
            g_shear_bg[ry * W + cx] = v;
        }
    }
    if (e->fb_blit((uint32_t)ax, (uint32_t)ay, (uint32_t)W,
                   (uint32_t)H, g_shear_bg) != 0) {
        return 0;
    }
    return 1;
}

static int64_t gdi_text_out(compat_regs *r) {
    uint64_t hdc;
    pe_window *w = gdi_dc(r, &hdc);
    if (w == NULL) {
        g_last_error = 87;
        return 0;
    }
    int32_t x = (int32_t)(uint32_t)r->rdx;
    int32_t y = (int32_t)(uint32_t)r->r8;
    uint64_t str_ptr = r->r9;
    int32_t len = (int32_t)(uint32_t)stack_arg(r, 5);
    if (len < 0 || len > 128 || !compat_ptr_ok(str_ptr, (size_t)len)) {
        g_last_error = 998;
        return 0;
    }
    char buf[129];
    memcpy(buf, (const void *)(uintptr_t)str_ptr, (size_t)len);
    buf[len] = '\0';
    const compat_ext_io *e = gui_ext();
    if (e == NULL || e->fb_text == NULL) {
        g_last_error = 50; /* ERROR_NOT_SUPPORTED */
        return 0;
    }
    if (x < 0 || y < 0 || x >= (int32_t)w->w ||
        y >= (int32_t)w->h) {
        return 1; /* 領域外: 描くものが無い */
    }
    /* フォントが選択されていて AA フックがあれば、
     * その大きさと太さで描く (段階 6)。幅は em 単位の
     * 見積もりで窓の右端に収まる文字数に切る (実幅は
     * プロポーショナルのため見積もり以下になる)。
     * 行の矩形がすっぽり隠れていたら描かず、半分隠れて
     * いたら描いたうえで遮った窓へ被害を伝える。 */
    int32_t fpx;
    int fbold, fund, fstrike, fital;
    if (w->font != 0 && e->fb_text_aa != NULL &&
        font_resolve(w->font, &fpx, &fbold, &fund,
                     &fstrike, &fital) == 0) {
        size_t maxch = (size_t)((int32_t)w->w - x) /
                       (size_t)fpx;
        if (maxch == 0) {
            return 1;
        }
        if ((size_t)len > maxch) {
            buf[maxch] = '\0';
            len = (int32_t)maxch;
        }
        int wi = win_slot_of(w);
        int32_t ax = w->x + x, ay = w->y + y;
        /* 合成斜体 (段階 14): ずらし分だけ占有幅が
         * 広がるので、遮蔽判定も広げた矩形で行う。 */
        int use_shear = fital && e->fb_blit != NULL &&
                        e->fb_get_pixel != NULL;
        int32_t sh0 = use_shear
                          ? ((fpx > 1)
                                 ? ((fpx - 1) * (fpx / 4)) / fpx
                                 : 0)
                          : 0;
        int32_t ax2 = ax + len * fpx + sh0, ay2 = ay + fpx;
        int full = 0;
        for (int u = 0; u < PE_MAX_WINDOWS; u++) {
            if (!win_occludes(u, wi)) {
                continue;
            }
            pe_window *o = &g_windows[u];
            if (o->x < ax2 && o->x + (int32_t)o->w > ax &&
                o->y < ay2 && o->y + (int32_t)o->h > ay) {
                if (o->x <= ax &&
                    o->x + (int32_t)o->w >= ax2 &&
                    o->y <= ay &&
                    o->y + (int32_t)o->h >= ay2) {
                    full = 1;
                } else {
                    occluder_damage(u);
                }
            }
        }
        if (full) {
            return 1;
        }
        if (use_shear &&
            text_out_shear(e, ax, ay, buf, w->text_color,
                           fpx, fbold, len * fpx)) {
            /* 斜体で描けた。装飾線は下で通常どおり。 */
        } else if (e->fb_text_aa((uint32_t)ax,
                                 (uint32_t)ay, buf,
                                 w->text_color, fpx,
                                 fbold) != 0) {
            g_last_error = 50;
            return 0;
        }
        /* 装飾線 (段階 12): 下線は em 枠の下端の内側、
         * 取消線は em 枠の中央。太さは px / 16 (最小
         * 1px)。横幅は文字本体と同じ見積もり幅
         * (len x px) で、色は文字色。遮蔽は文字本体と
         * 同じ行矩形で判定済みなので、線も同じ
         * クリップで塗る。 */
        if (fund || fstrike) {
            int32_t th = fpx / 16;
            if (th < 1) {
                th = 1;
            }
            if (fund) {
                fill_abs_clipped(ax, ay + fpx - th - 1,
                                 (uint32_t)(len * fpx),
                                 (uint32_t)th, w->text_color,
                                 wi);
            }
            if (fstrike) {
                fill_abs_clipped(ax, ay + fpx / 2,
                                 (uint32_t)(len * fpx),
                                 (uint32_t)th, w->text_color,
                                 wi);
            }
        }
        return 1;
    }
    /* 文字は 16px 幅 (8px フォントの 2 倍)。窓の右端で切る。 */
    size_t maxch = (size_t)((int32_t)w->w - x) / 16;
    if ((size_t)len > maxch) {
        buf[maxch] = '\0';
    }
    gui_text(w, x, y, buf, w->text_color);
    return 1;
}

static uint32_t isqrt_u64(uint64_t v) {
    uint32_t r = 0;
    uint32_t bit = 1u << 30;
    while (bit > v) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (v >= (uint64_t)r + bit) {
            v -= (uint64_t)r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

static int64_t gdi_ellipse(compat_regs *r) {
    uint64_t hdc;
    pe_window *w = gdi_dc(r, &hdc);
    if (w == NULL) {
        g_last_error = 87;
        return 0;
    }
    int32_t l = (int32_t)(uint32_t)r->rdx;
    int32_t t = (int32_t)(uint32_t)r->r8;
    int32_t rt = (int32_t)(uint32_t)r->r9;
    int32_t b = (int32_t)(uint32_t)stack_arg(r, 5);
    int kind;
    uint32_t bcolor, pw_dummy;
    if (obj_resolve(w->brush, &kind, &bcolor, &pw_dummy) != 0) {
        g_last_error = 87;
        return 0;
    }
    int32_t rx = (rt - l) / 2;
    int32_t ry = (b - t) / 2;
    if (rx <= 0 || ry <= 0) {
        return 0;
    }
    int32_t cx = l + rx;
    int32_t cy = t + ry;
    uint32_t pcolor = PE_COLOR_NONE;
    int pkind;
    obj_resolve(w->pen, &pkind, &pcolor, &pw_dummy);
    for (int32_t y = t; y < b; y++) {
        int32_t dy = y - cy;
        uint64_t term = (uint64_t)(rx * rx) *
                        (uint64_t)(ry * ry - dy * dy);
        uint32_t dx = isqrt_u64(term / (uint64_t)(ry * ry));
        if (bcolor != PE_COLOR_NONE) {
            gui_fill(w, cx - (int32_t)dx, y, dx * 2 + 1, 1,
                     bcolor);
        }
        if (pcolor != PE_COLOR_NONE) {
            gui_fill(w, cx - (int32_t)dx, y, 1, 1, pcolor);
            gui_fill(w, cx + (int32_t)dx, y, 1, 1, pcolor);
        }
    }
    return 1;
}

/* GUI 系 (USER32/GDI32) の振り分け。扱ったら 1。 */
static int pe_gui_dispatch(const char *fn, compat_regs *r,
                           int64_t *out) {
    /* ---- USER32 ---- */
    if (strcmp(fn, "RegisterClassExA") == 0) {
        *out = win_register_class(r, 1);
        return 1;
    }
    if (strcmp(fn, "RegisterClassA") == 0) {
        *out = win_register_class(r, 0);
        return 1;
    }
    if (strcmp(fn, "CreateWindowExA") == 0) {
        *out = win_create_window(r, 1);
        return 1;
    }
    if (strcmp(fn, "CreateWindowA") == 0) {
        *out = win_create_window(r, 0);
        return 1;
    }
    if (strcmp(fn, "ShowWindow") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        int prev = g_windows[wi].visible;
        g_windows[wi].visible = (r->rdx != 0);
        if (g_windows[wi].visible) {
            g_windows[wi].dirty = 1;
            if (g_windows[wi].parent < 0) {
                /* 表示するトップレベル窓は手前へ。 */
                z_raise(wi);
            }
            if (g_windows[wi].ctrl != PE_CTRL_NONE) {
                ctrl_paint_slot(wi);
            } else if (g_windows[wi].parent < 0) {
                g_active_win = wi;
                g_focus_win = wi;
            }
            menu_repaint_window(wi);
        }
        *out = prev;
        return 1;
    }
    if (strcmp(fn, "DestroyWindow") == 0) {
        *out = win_destroy_window(r->rcx, 0);
        return 1;
    }
    if (strcmp(fn, "DefWindowProcA") == 0) {
        *out = win_def_window_proc(r);
        return 1;
    }
    if (strcmp(fn, "DefDlgProcA") == 0) {
        *out = win_def_dlg_proc(r);
        return 1;
    }
    if (strcmp(fn, "GetMessageA") == 0) {
        *out = win_get_message(r, 0);
        return 1;
    }
    if (strcmp(fn, "PeekMessageA") == 0) {
        *out = win_get_message(r, 1);
        return 1;
    }
    if (strcmp(fn, "TranslateMessage") == 0) {
        *out = win_translate_message(r);
        return 1;
    }
    if (strcmp(fn, "DispatchMessageA") == 0) {
        *out = win_dispatch_message(r);
        return 1;
    }
    if (strcmp(fn, "SendMessageA") == 0) {
        *out = win_send_message(r);
        return 1;
    }
    if (strcmp(fn, "PostMessageA") == 0) {
        if (win_index(r->rcx) < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        *out = queue_push(r->rcx, (uint32_t)r->rdx, r->r8, r->r9,
                          0) == 0
                   ? 1
                   : 0;
        return 1;
    }
    if (strcmp(fn, "PostQuitMessage") == 0) {
        g_quit_set = 1;
        g_quit_code = (uint32_t)r->rcx;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "InvalidateRect") == 0) {
        if (r->rcx == 0) {
            for (int i = 0; i < PE_MAX_WINDOWS; i++) {
                if (g_windows[i].used) {
                    g_windows[i].dirty = 1;
                }
            }
            *out = 1;
            return 1;
        }
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        g_windows[wi].dirty = 1;
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "UpdateWindow") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        if (g_windows[wi].ctrl != PE_CTRL_NONE) {
            if (g_windows[wi].dirty) {
                g_windows[wi].dirty = 0;
                ctrl_paint_slot(wi);
            }
            *out = 1;
            return 1;
        }
        if (!g_windows[wi].dirty) {
            *out = 1;
            return 1;
        }
        if (call_push(PE_CALL_UPDATE, g_windows[wi].wndproc,
                      r->rcx, WM_PAINT, 0, 0, 1) != 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        *out = 0; /* yield 中 */
        return 1;
    }
    if (strcmp(fn, "BeginPaint") == 0) {
        *out = win_begin_paint(r);
        return 1;
    }
    if (strcmp(fn, "EndPaint") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        g_windows[wi].painting = 0;
        const compat_ext_io *e = gui_ext();
        if (e != NULL && e->fb_flush != NULL) {
            e->fb_flush();
        }
        /* 親の描画で上書きされた子コントロールと
         * メニューバーを戻す。 */
        ctrl_repaint_children(wi);
        menu_repaint_window(wi);
        /* 開いているポップアップがあれば、その階層も
         * 戻す (段階 13: Esc で 1 階層戻した後の
         * ゲストの再描画で残りの階層が消えないように、
         * バーと同じ流儀で復旧する)。 */
        popup_repaint_levels();
        /* 開いているドロップ一覧も同じ流儀で戻す
         * (段階 16: 所有者窓の再描画が一覧の上を
         * 塗ると、オーナードロー項目のゲスト描画が
         * 消えたままになるため。ホスト描画の一覧は
         * その場で描き直し、オーナードローは印を
         * 立て直して次の待ちで届け直す)。 */
        cb_drop_paint();
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "GetDC") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        *out = (int64_t)win_hdc(wi);
        return 1;
    }
    if (strcmp(fn, "ReleaseDC") == 0) {
        *out = (win_index(r->rcx) >= 0 && dc_window(r->rdx) != NULL)
                   ? 1
                   : 0;
        return 1;
    }
    if (strcmp(fn, "GetClientRect") == 0 ||
        strcmp(fn, "GetWindowRect") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0 || !compat_ptr_ok(r->rdx, 16)) {
            g_last_error = (wi < 0) ? 1400 : 998;
            *out = 0;
            return 1;
        }
        pe_window *w = &g_windows[wi];
        int32_t *q = (int32_t *)(uintptr_t)r->rdx;
        if (fn[3] == 'C') { /* GetClientRect */
            q[0] = 0;
            q[1] = 0;
            q[2] = (int32_t)w->w;
            q[3] = (int32_t)w->h;
        } else {
            q[0] = w->x;
            q[1] = w->y;
            q[2] = w->x + (int32_t)w->w;
            q[3] = w->y + (int32_t)w->h;
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "SetWindowTextA") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        char title[512];
        if (guest_copy_in_str(r->rdx, title, sizeof(title)) != 0) {
            g_last_error = 998;
            *out = 0;
            return 1;
        }
        edit_prog_set_snapshot(&g_windows[wi]);
        win_set_text(&g_windows[wi], title);
        if (g_windows[wi].ctrl != PE_CTRL_NONE) {
            ctrl_paint_slot(wi);
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "GetWindowTextA") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        int32_t max = (int32_t)(uint32_t)r->r8;
        if (max <= 0 || !compat_ptr_ok(r->rdx, (size_t)max)) {
            g_last_error = 998;
            *out = 0;
            return 1;
        }
        *out = (int64_t)win_copy_text_out(
            &g_windows[wi], (char *)(uintptr_t)r->rdx,
            (size_t)max);
        return 1;
    }
    if (strcmp(fn, "IsWindow") == 0) {
        *out = win_index(r->rcx) >= 0 ? 1 : 0;
        return 1;
    }
    if (strcmp(fn, "GetSystemMetrics") == 0) {
        if (r->rcx == 0) {
            *out = COMPAT_FB_WIDTH;
        } else if (r->rcx == 1) {
            *out = COMPAT_FB_HEIGHT;
        } else {
            *out = 0;
        }
        return 1;
    }
    if (strcmp(fn, "SetFocus") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        /* 無効な窓にはフォーカスを移さない (段階 8)。 */
        if (!win_chain_enabled(wi)) {
            *out = 0;
            return 1;
        }
        uint64_t prev = (g_focus_win >= 0 &&
                         g_windows[g_focus_win].used)
                            ? win_hwnd(g_focus_win)
                            : 0;
        gui_set_focus(wi);
        if (g_windows[wi].parent < 0) {
            g_active_win = wi;
        }
        *out = (int64_t)prev;
        return 1;
    }
    if (strcmp(fn, "GetFocus") == 0) {
        int f = (g_focus_win >= 0 && g_windows[g_focus_win].used)
                    ? g_focus_win
                    : g_active_win;
        *out = (f >= 0) ? (int64_t)win_hwnd(f) : 0;
        return 1;
    }
    if (strcmp(fn, "MessageBoxA") == 0) {
        *out = win_message_box(r);
        return 1;
    }
    if (strcmp(fn, "CreateMenu") == 0 ||
        strcmp(fn, "CreatePopupMenu") == 0) {
        *out = win_create_menu();
        return 1;
    }
    if (strcmp(fn, "AppendMenuA") == 0) {
        *out = win_append_menu(r);
        return 1;
    }
    if (strcmp(fn, "SetMenu") == 0) {
        *out = win_set_menu(r);
        return 1;
    }
    if (strcmp(fn, "GetMenu") == 0) {
        int wi = win_index(r->rcx);
        *out = (wi >= 0 && g_windows[wi].menu >= 0)
                   ? (int64_t)menu_handle(g_windows[wi].menu)
                   : 0;
        return 1;
    }
    if (strcmp(fn, "DestroyMenu") == 0) {
        *out = win_destroy_menu(r);
        return 1;
    }
    if (strcmp(fn, "DrawMenuBar") == 0) {
        int wi = win_index(r->rcx);
        if (wi < 0) {
            g_last_error = 1400;
            *out = 0;
            return 1;
        }
        menu_repaint_window(wi);
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "TrackPopupMenu") == 0) {
        *out = win_track_popup_menu(r);
        return 1;
    }
    if (strcmp(fn, "LoadCursorA") == 0) {
        /* (hInstance, lpCursorName)。標準カーソルは
         * MAKEINTRESOURCE の ID で指定する。文字列の
         * 名前 (ファイル由来のカーソル) は未対応で、
         * 失敗を返す (見せかけの成功はしない)。 */
        if (r->rdx >= 0x10000) {
            g_last_error = 1813;
            *out = 0;
            return 1;
        }
        int shape = cursor_shape_of_id((uint32_t)r->rdx);
        if (shape < 0) {
            g_last_error = 1813;
            *out = 0;
            return 1;
        }
        *out = (int64_t)(PE_CURSOR_BASE + (uint64_t)shape);
        return 1;
    }
    if (strcmp(fn, "SetCursor") == 0) {
        /* 戻り値は前のカーソル。NULL は非表示にする。
         * 実際の描画はランナーが pe_gui_cursor_shape を
         * 見てゲスト窓の上で行う。 */
        uint64_t prev = (g_cursor_cur != 0) ? g_cursor_cur
                                            : PE_CURSOR_BASE;
        if (r->rcx == 0) {
            g_cursor_cur = PE_CURSOR_BASE + 0xFF;
            *out = (int64_t)prev;
            return 1;
        }
        if (cursor_shape_of_handle(r->rcx) < 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        g_cursor_cur = r->rcx;
        *out = (int64_t)prev;
        return 1;
    }
    /* ---- 段階 7: タイマー・クリップボード・窓配置 ---- */
    if (strcmp(fn, "SetTimer") == 0) {
        *out = win_set_timer(r);
        return 1;
    }
    if (strcmp(fn, "KillTimer") == 0) {
        *out = win_kill_timer(r);
        return 1;
    }
    if (strcmp(fn, "MoveWindow") == 0) {
        *out = win_move_window(r);
        return 1;
    }
    if (strcmp(fn, "SetWindowPos") == 0) {
        *out = win_set_window_pos(r);
        return 1;
    }
    if (strcmp(fn, "OpenClipboard") == 0) {
        *out = win_open_clipboard(r);
        return 1;
    }
    if (strcmp(fn, "CloseClipboard") == 0) {
        *out = win_close_clipboard();
        return 1;
    }
    if (strcmp(fn, "EmptyClipboard") == 0) {
        *out = win_empty_clipboard();
        return 1;
    }
    if (strcmp(fn, "SetClipboardData") == 0) {
        *out = win_set_clipboard_data(r);
        return 1;
    }
    if (strcmp(fn, "GetClipboardData") == 0) {
        *out = win_get_clipboard_data(r);
        return 1;
    }
    if (strcmp(fn, "IsClipboardFormatAvailable") == 0) {
        *out = win_is_clipboard_format_available(r);
        return 1;
    }
    /* ---- 段階 15: 形式の列挙と窓の保持値 ---- */
    if (strcmp(fn, "EnumClipboardFormats") == 0) {
        *out = win_enum_clipboard_formats(r);
        return 1;
    }
    if (strcmp(fn, "GetWindowLongA") == 0) {
        *out = win_get_window_long(r);
        return 1;
    }
    if (strcmp(fn, "GetWindowContextHelpId") == 0) {
        *out = win_get_window_context_help_id(r);
        return 1;
    }
    if (strcmp(fn, "SetWindowContextHelpId") == 0) {
        *out = win_set_window_context_help_id(r);
        return 1;
    }
    /* ---- 段階 8: スクロールバー・ダイアログ補助・
     * 有効化・小物 ---- */
    if (strcmp(fn, "SetScrollRange") == 0) {
        *out = win_set_scroll_range(r);
        return 1;
    }
    if (strcmp(fn, "GetScrollRange") == 0) {
        *out = win_get_scroll_range(r);
        return 1;
    }
    if (strcmp(fn, "SetScrollPos") == 0) {
        *out = win_set_scroll_pos(r);
        return 1;
    }
    if (strcmp(fn, "GetScrollPos") == 0) {
        *out = win_get_scroll_pos(r);
        return 1;
    }
    if (strcmp(fn, "SetScrollInfo") == 0) {
        *out = win_set_scroll_info(r);
        return 1;
    }
    if (strcmp(fn, "GetScrollInfo") == 0) {
        *out = win_get_scroll_info(r);
        return 1;
    }
    if (strcmp(fn, "GetDlgItem") == 0) {
        *out = win_get_dlg_item(r);
        return 1;
    }
    /* ダイアログテンプレート (段階 9)。Param 系も
     * 間接形式も、メモリ上のテンプレートへのポインタ
     * を受ける (この層に資源は無い)。 */
    if (strcmp(fn, "DialogBoxParamA") == 0 ||
        strcmp(fn, "DialogBoxIndirectParamA") == 0) {
        *out = (uint64_t)win_dialog_box(r);
        return 1;
    }
    if (strcmp(fn, "CreateDialogParamA") == 0 ||
        strcmp(fn, "CreateDialogIndirectParamA") == 0) {
        *out = (uint64_t)win_create_dialog(r);
        return 1;
    }
    if (strcmp(fn, "EndDialog") == 0) {
        *out = (uint64_t)win_end_dialog(r);
        return 1;
    }
    if (strcmp(fn, "SetDlgItemTextA") == 0) {
        *out = win_set_dlg_item_text(r);
        return 1;
    }
    if (strcmp(fn, "GetDlgItemTextA") == 0) {
        *out = win_get_dlg_item_text(r);
        return 1;
    }
    if (strcmp(fn, "SetDlgItemInt") == 0) {
        *out = win_set_dlg_item_int(r);
        return 1;
    }
    if (strcmp(fn, "GetDlgItemInt") == 0) {
        *out = win_get_dlg_item_int(r);
        return 1;
    }
    if (strcmp(fn, "EnableWindow") == 0) {
        *out = win_enable_window(r);
        return 1;
    }
    if (strcmp(fn, "IsWindowEnabled") == 0) {
        *out = win_is_window_enabled(r);
        return 1;
    }
    if (strcmp(fn, "GetWindowTextLengthA") == 0) {
        *out = win_get_window_text_length(r);
        return 1;
    }
    if (strcmp(fn, "IsWindowVisible") == 0) {
        *out = win_is_window_visible(r);
        return 1;
    }
    if (strcmp(fn, "GetParent") == 0) {
        *out = win_get_parent(r);
        return 1;
    }
    if (strcmp(fn, "GetWindow") == 0) {
        *out = win_get_window(r);
        return 1;
    }
    if (strcmp(fn, "GetOpenFileNameA") == 0) {
        *out = win_get_open_file_name(r, 0);
        return 1;
    }
    if (strcmp(fn, "GetSaveFileNameA") == 0) {
        *out = win_get_open_file_name(r, 1);
        return 1;
    }
    if (strcmp(fn, "CommDlgExtendedError") == 0) {
        /* 段階 11: 直近の共通ダイアログの拡張エラー
         * (この層では FNERR_BUFFERTOOSMALL のみ)。 */
        *out = g_cdlg_err;
        return 1;
    }
    if (strcmp(fn, "FillRect") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL || !compat_ptr_ok(r->rdx, 16)) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        const int32_t *q = (const int32_t *)(uintptr_t)r->rdx;
        int kind;
        uint32_t color, dummy;
        if (obj_resolve(r->r8, &kind, &color, &dummy) != 0 ||
            kind != 2) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        if (color == PE_COLOR_NONE) {
            *out = 1; /* NULL ブラシ: 描かないのが正しい動作 */
            return 1;
        }
        if (gui_fill(w, q[0], q[1],
                     (uint32_t)(q[2] - q[0]),
                     (uint32_t)(q[3] - q[1]), color) != 0) {
            g_last_error = 50;
            *out = 0;
            return 1;
        }
        *out = 1;
        return 1;
    }
    /* ---- GDI32 ---- */
    if (strcmp(fn, "GetStockObject") == 0) {
        int kind;
        uint32_t color, width;
        uint64_t h = PE_STOCK_BASE + (r->rcx & 0xFFFF);
        if (r->rcx > 17 ||
            stock_resolve(h, &kind, &color, &width) != 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "CreateSolidBrush") == 0) {
        for (int i = 0; i < PE_MAX_GOBJECTS; i++) {
            if (!g_gobjs[i].used) {
                g_gobjs[i].used = 1;
                g_gobjs[i].kind = 2;
                g_gobjs[i].color = (uint32_t)r->rcx;
                g_gobjs[i].width = 0;
                *out = (int64_t)(PE_OBJ_BASE + (uint64_t)i);
                return 1;
            }
        }
        g_last_error = 87;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "CreatePen") == 0) {
        uint32_t style = (uint32_t)r->rcx;
        if (style != 0 && style != 5) { /* PS_SOLID / PS_NULL */
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        int32_t width = (int32_t)(uint32_t)r->rdx;
        if (width < 1) {
            width = 1;
        }
        if (width > 8) {
            width = 8;
        }
        for (int i = 0; i < PE_MAX_GOBJECTS; i++) {
            if (!g_gobjs[i].used) {
                g_gobjs[i].used = 1;
                g_gobjs[i].kind = 1;
                g_gobjs[i].color = (style == 5)
                                       ? PE_COLOR_NONE
                                       : (uint32_t)r->r8;
                g_gobjs[i].width = (uint32_t)width;
                *out = (int64_t)(PE_OBJ_BASE + (uint64_t)i);
                return 1;
            }
        }
        g_last_error = 87;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "DeleteObject") == 0) {
        uint64_t h = r->rcx;
        int kind;
        uint32_t color, width;
        if (stock_resolve(h, &kind, &color, &width) == 0) {
            *out = 1; /* ストックは消すものが無い */
            return 1;
        }
        if (h >= PE_OBJ_BASE &&
            h < PE_OBJ_BASE + PE_MAX_GOBJECTS &&
            g_gobjs[h - PE_OBJ_BASE].used) {
            g_gobjs[h - PE_OBJ_BASE].used = 0;
            *out = 1;
            return 1;
        }
        g_last_error = 87;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "CreateFontA") == 0) {
        /* (cHeight, cWidth, escapement, orientation,
         * weight, italic, underline, strikeOut, ...,
         * face)。使うのは高さと太さ (第 5 引数)、
         * 斜体 (第 6)、下線 (第 7)、取消線 (第 8)。
         * 斜体は段階 14 で AA 描画パスの合成斜体
         * として反映する。 */
        uint64_t h = font_create(
            (int32_t)(uint32_t)r->rcx,
            (int32_t)(uint32_t)stack_arg(r, 5),
            (int)(uint32_t)stack_arg(r, 7),
            (int)(uint32_t)stack_arg(r, 8),
            (int)(uint32_t)stack_arg(r, 6));
        if (h == 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "CreateFontIndirectA") == 0) {
        /* LOGFONTA: lfHeight +0、lfWeight +16、
         * lfItalic +20、lfUnderline +21、
         * lfStrikeOut +22、lfFaceName +28。 */
        if (!compat_ptr_ok(r->rcx, 60)) {
            g_last_error = 998;
            *out = 0;
            return 1;
        }
        const uint8_t *q = (const uint8_t *)(uintptr_t)r->rcx;
        int32_t height = *(const int32_t *)(q + 0);
        int32_t weight = *(const int32_t *)(q + 16);
        uint64_t h = font_create(height, weight, q[21],
                                 q[22], q[20]);
        if (h == 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "SelectObject") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        /* フォントはペン/ブラシと別枠で持つ (段階 6)。 */
        int32_t fpx;
        int fbold, fund, fstrike, fital;
        if (font_resolve(r->rdx, &fpx, &fbold, &fund,
                         &fstrike, &fital) == 0) {
            *out = (int64_t)(w->font != 0
                                 ? w->font
                                 : PE_STOCK_BASE + 17);
            w->font = r->rdx;
            return 1;
        }
        int kind;
        uint32_t color, width;
        if (obj_resolve(r->rdx, &kind, &color, &width) != 0 ||
            kind == 3) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        if (kind == 1) {
            *out = (int64_t)w->pen;
            w->pen = r->rdx;
        } else {
            *out = (int64_t)w->brush;
            w->brush = r->rdx;
        }
        return 1;
    }
    if (strcmp(fn, "SetTextColor") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        uint32_t prev = w->text_color;
        w->text_color = (uint32_t)r->rdx;
        *out = (int64_t)prev;
        return 1;
    }
    if (strcmp(fn, "SetBkColor") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        uint32_t prev = w->bk_color;
        w->bk_color = (uint32_t)r->rdx;
        *out = (int64_t)prev;
        return 1;
    }
    if (strcmp(fn, "TextOutA") == 0) {
        *out = gdi_text_out(r);
        return 1;
    }
    if (strcmp(fn, "Rectangle") == 0) {
        uint64_t hdc;
        pe_window *w = gdi_dc(r, &hdc);
        if (w == NULL) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }

        int32_t l = (int32_t)(uint32_t)r->rdx;
        int32_t t = (int32_t)(uint32_t)r->r8;
        int32_t rt = (int32_t)(uint32_t)r->r9;
        int32_t b = (int32_t)(uint32_t)stack_arg(r, 5);
        int kind;
        uint32_t color, pwidth;
        if (obj_resolve(w->brush, &kind, &color, &pwidth) == 0 &&
            color != PE_COLOR_NONE) {
            gui_fill(w, l, t, (uint32_t)(rt - l),
                     (uint32_t)(b - t), color);
        }
        if (obj_resolve(w->pen, &kind, &color, &pwidth) == 0 &&
            color != PE_COLOR_NONE) {
            if (pwidth < 1) {
                pwidth = 1;
            }
            gui_fill(w, l, t, (uint32_t)(rt - l), pwidth, color);
            gui_fill(w, l, b - (int32_t)pwidth,
                     (uint32_t)(rt - l), pwidth, color);
            gui_fill(w, l, t, pwidth, (uint32_t)(b - t), color);
            gui_fill(w, rt - (int32_t)pwidth, t, pwidth,
                     (uint32_t)(b - t), color);
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "Ellipse") == 0) {
        *out = gdi_ellipse(r);
        return 1;
    }
    if (strcmp(fn, "MoveToEx") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        if (r->r9 != 0) {
            if (!compat_ptr_ok(r->r9, 8)) {
                g_last_error = 998;
                *out = 0;
                return 1;
            }
            int32_t *q = (int32_t *)(uintptr_t)r->r9;
            q[0] = w->cur_x;
            q[1] = w->cur_y;
        }
        w->cur_x = (int32_t)(uint32_t)r->rdx;
        w->cur_y = (int32_t)(uint32_t)r->r8;
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "LineTo") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        int kind;
        uint32_t color, pwidth;
        if (obj_resolve(w->pen, &kind, &color, &pwidth) != 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        int32_t x0 = w->cur_x, y0 = w->cur_y;
        int32_t x1 = (int32_t)(uint32_t)r->rdx;
        int32_t y1 = (int32_t)(uint32_t)r->r8;
        w->cur_x = x1;
        w->cur_y = y1;
        if (color == PE_COLOR_NONE) {
            *out = 1;
            return 1;
        }
        if (pwidth < 1) {
            pwidth = 1;
        }
        /* Bresenham で 1 点ずつ置く。 */
        int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
        int32_t sx = x0 < x1 ? 1 : -1;
        int32_t dy = y1 > y0 ? y0 - y1 : y1 - y0;
        int32_t sy = y0 < y1 ? 1 : -1;
        int32_t err = dx + dy;
        for (;;) {
            gui_fill(w, x0, y0, pwidth, pwidth, color);
            if (x0 == x1 && y0 == y1) {
                break;
            }
            int32_t e2 = 2 * err;
            if (e2 >= dy) {
                err += dy;
                x0 += sx;
            }
            if (e2 <= dx) {
                err += dx;
                y0 += sy;
            }
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "SetPixel") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        int32_t x = (int32_t)(uint32_t)r->rdx;
        int32_t y = (int32_t)(uint32_t)r->r8;
        if (x < 0 || y < 0 || x >= (int32_t)w->w ||
            y >= (int32_t)w->h) {
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        if (gui_fill(w, x, y, 1, 1, (uint32_t)r->r9) != 0) {
            g_last_error = 50;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        *out = (int64_t)(uint32_t)r->r9;
        return 1;
    }
    if (strcmp(fn, "GetPixel") == 0) {
        pe_window *w = dc_window(r->rcx);
        if (w == NULL) {
            g_last_error = 87;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        int32_t x = (int32_t)(uint32_t)r->rdx;
        int32_t y = (int32_t)(uint32_t)r->r8;
        const compat_ext_io *e = gui_ext();
        if (x < 0 || y < 0 || x >= (int32_t)w->w ||
            y >= (int32_t)w->h || e == NULL ||
            e->fb_get_pixel == NULL) {
            g_last_error = 50;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        uint32_t rgb = 0;
        if (e->fb_get_pixel((uint32_t)(w->x + x),
                            (uint32_t)(w->y + y), &rgb) != 0) {
            g_last_error = 50;
            *out = (int64_t)CLR_INVALID;
            return 1;
        }
        *out = (int64_t)rgb;
        return 1;
    }
    return 0;
}

/* ================================================================
 * CRT (msvcrt.dll) と KERNEL32 補完 (段階 C2)
 *
 * MinGW 系バイナリの起動列と本体が使う CRT の中核を
 * ホスト実装する。stdio の FILE 実体は CRT データ
 * ページの _iob 配列で、状態は g_crt_stdio が持つ。
 * 文字コード変換の多バイト側は CP932 に統一する
 * (GetACP が返す値と同じ。この層のロケール名は
 * setlocale が "C" を返すが、変換は一貫して CP932)。
 * 改行変換 (テキストモード) は行わない: 入出力は
 * 常にバイナリ相当で、_fmode は保持されるだけ。
 * ================================================================ */

#include "charset_tables.h"

/* stdio / 低レベル fd の状態 (1 件分)。fd はコンソール
 * (0 / 1 / 2) か pe_file のハンドル。raw は _open で
 * 開いた素の fd (FILE としては見せない)。 */
typedef struct {
    int used;
    int raw;
    uint64_t fd;
    int eof;
    int err;
    int has_unget;
    uint8_t unget;
} crt_stdio;

static crt_stdio g_crt_stdio[PE_CRT_IOB_COUNT];
static uint64_t g_signals[32];
static uint64_t g_matherr_fn;
static uint64_t g_cmdline_w_va;
static int g_argc;
static uint64_t g_argv_va;
static uint64_t g_envp_va;
static uint64_t g_wenvp_va; /* ワイド環境配列 (段階 C3) */
static uint64_t g_wargv_va; /* ワイド引数配列 (段階 C3) */
static int g_args_built;
static uint64_t g_strerror_buf;
static uint64_t g_locale_buf;
static uint64_t g_getenv_bufs[4];
static int g_getenv_rot;
static uint64_t g_strtok_save;
static int g_w2mb_used_default;
/* 段階 C3 の CRT 状態: argv 構成モード、new モード、
 * 無効パラメータハンドラ、quick_exit 用登録表。 */
static int g_argv_mode_narrow;
static int g_argv_mode_wide;
static int g_new_mode;
static uint64_t g_invalid_param_handler;
#define PE_QUICK_ATEXIT_MAX 32
static uint64_t g_quick_atexit[PE_QUICK_ATEXIT_MAX];
static int g_quick_atexit_len;
/* 段階 C3 の動的解決表 (定義は LoadLibrary 節)。 */
static int g_dyn_count;
/* 段階 C4: TLS の値はスレッドごとに分かれる (添字は
 * スロット番号)。確保状態 (g_tls_used) はプロセス共通。 */
static uint64_t g_tls_values[PE_MAX_THREADS][64];
static uint64_t g_tls_used; /* 64 スロット分のビット */
static uint64_t g_ue_filter;
static int g_app_type;

static void pe_crt_reset(void) {
    memset(g_crt_stdio, 0, sizeof(g_crt_stdio));
    for (int i = 0; i < 3; i++) {
        g_crt_stdio[i].used = 1;
        g_crt_stdio[i].fd = (uint64_t)i;
    }
    memset(g_signals, 0, sizeof(g_signals));
    g_matherr_fn = 0;
    g_cmdline_w_va = 0;
    g_argc = 0;
    g_argv_va = 0;
    g_envp_va = 0;
    g_wenvp_va = 0;
    g_wargv_va = 0;
    g_args_built = 0;
    g_argv_mode_narrow = 0;
    g_argv_mode_wide = 0;
    g_new_mode = 0;
    g_invalid_param_handler = 0;
    g_quick_atexit_len = 0;
    g_dyn_count = 0;
    g_strerror_buf = 0;
    g_locale_buf = 0;
    memset(g_getenv_bufs, 0, sizeof(g_getenv_bufs));
    g_getenv_rot = 0;
    g_strtok_save = 0;
    g_w2mb_used_default = 0;
    memset(g_tls_values, 0, sizeof(g_tls_values));
    g_tls_used = 0;
    g_ue_filter = 0;
    g_app_type = 0;
    g_crt_seq = CRT_SEQ_NONE;
    g_atexit_len = 0;
    g_startup_inflight = 0;
    g_startup_pos = 0;
    g_startup_cb = 0;
    g_startup_main_done = 0;
    g_startup_failed_flag = 0;
    g_startup_last_result = 0;
    g_startup_last_main = 0;
}

/* ================================================================
 * 協調スレッドと同期 (段階 C4)
 *
 * 意味論は pe.h の契約どおり: 切り替えは待ちと終了の
 * ときだけ (協調実行)。ここは方針 (スレッド表・同期
 * オブジェクト・スケジューラ) を持ち、実メモリの用意と
 * 文脈の再開はランナーが担う。
 * ================================================================ */

#define THR_FREE 0
#define THR_NEW 1     /* 作られたがまだ走っていない */
#define THR_RUNNING 2 /* 現在の区間を実行中 */
#define THR_READY 3   /* 文脈を保存済みで再開できる */
#define THR_BLOCKED 4 /* 待ち (wait_kind が内容) */
#define THR_EXITED 5

#define WAITK_NONE 0
#define WAITK_OBJECTS 1 /* ハンドル集合への待ち */
#define WAITK_CS 2      /* CriticalSection への待ち */
#define WAITK_SLEEP 3   /* Sleep の期限待ち */

#define PE_WAIT_MAX 64 /* WaitForMultipleObjects の上限 */
#define WAIT_TIMEOUT_VAL 0x102u /* WAIT_TIMEOUT */
#define WAIT_FAILED_VAL 0xFFFFFFFFu
#define STILL_ACTIVE_VAL 259u
#define PE_PSEUDO_THREAD_HANDLE (~0ULL - 1) /* GetCurrentThread */

typedef struct {
    int state;
    uint64_t frame[20]; /* READY/BLOCKED の保存文脈 */
    uint64_t start_fn;
    uint64_t start_arg;
    int exit_code;
    int suspend_count;
    int crt_thread; /* _beginthread 系で作られた */
    /* 待ちの記述 (BLOCKED のとき) */
    int wait_kind;
    uint64_t wait_handles[PE_WAIT_MAX];
    int wait_count;
    int wait_all;
    uint64_t wait_cs; /* WAITK_CS: CS のゲストアドレス */
    int has_deadline;
    uint32_t deadline; /* tick_ms 単位 */
    uint64_t wake_result; /* READY 化のときに frame[0] へ */
} pe_thread;

#define SYNC_EVENT 1
#define SYNC_MUTEX 2
#define SYNC_THREAD 3

typedef struct {
    int used;
    int kind;
    int manual_reset; /* EVENT */
    int signaled;     /* EVENT */
    int owner;        /* MUTEX: スロット (-1 = 空き) */
    int recursion;    /* MUTEX */
    int thread_slot;  /* THREAD */
} pe_sync_obj;

typedef struct {
    int used;
    uint64_t addr; /* ゲスト側 CRITICAL_SECTION のアドレス */
    int owner;     /* スロット (-1 = 空き) */
    int recursion;
} pe_cs_ent;

#define PE_MAX_CS 32

static pe_thread g_threads[PE_MAX_THREADS];
static pe_sync_obj g_sync[PE_MAX_SYNC_OBJS];
static pe_cs_ent g_cs_tab[PE_MAX_CS];
static int g_thread_cur; /* 実行中スロット (0 = メイン) */
static int g_thread_pending; /* PE_THR_* */
static int g_thread_any; /* ワーカーが作られたことがある */
static int g_thread_last_exit;

static void pe_thread_reset(void) {
    memset(g_threads, 0, sizeof(g_threads));
    memset(g_sync, 0, sizeof(g_sync));
    memset(g_cs_tab, 0, sizeof(g_cs_tab));
    g_threads[0].state = THR_RUNNING;
    g_thread_cur = 0;
    g_thread_pending = PE_THR_NONE;
    g_thread_any = 0;
    g_thread_last_exit = 0;
}

static uint32_t thr_tick(void) {
    return (g_pe_io.tick_ms != NULL) ? g_pe_io.tick_ms() : 0;
}

static int thr_tid(int slot) {
    return slot + 1;
}

int pe_thread_pending(void) {
    return g_thread_pending;
}

/* 現スレッドを待ちに入れてランナーへ切り替えを求める。
 * 戻り値はゲートの yield 経路で捨てられる (再開時に
 * frame[0] へ待ちの結果が入る)。 */
static void thread_request_switch(void) {
    g_thread_pending = PE_THR_SWITCH;
    gui_yield_pending = 1;
}

/* 現スレッドを終了させる (ExitThread / 開始ルーチンの
 * 復帰 / _endthread 系の共通処理)。所有していた
 * ミューテックスと CriticalSection は解放する
 * (ミューテックスの放棄は通常のシグナルとして扱う)。 */
static void thread_exit_current(uint32_t code) {
    pe_thread *t = &g_threads[g_thread_cur];
    t->state = THR_EXITED;
    t->exit_code = (int)code;
    t->wait_kind = WAITK_NONE;
    g_thread_last_exit = (int)code;
    for (int i = 0; i < PE_MAX_SYNC_OBJS; i++) {
        if (g_sync[i].used && g_sync[i].kind == SYNC_MUTEX &&
            g_sync[i].owner == g_thread_cur) {
            g_sync[i].owner = -1;
            g_sync[i].recursion = 0;
        }
    }
    for (int i = 0; i < PE_MAX_CS; i++) {
        if (g_cs_tab[i].used &&
            g_cs_tab[i].owner == g_thread_cur) {
            g_cs_tab[i].owner = -1;
            g_cs_tab[i].recursion = 0;
        }
    }
    g_thread_pending = PE_THR_EXITED;
    gui_yield_pending = 1;
}

int64_t pe_thread_returned(compat_regs *r) {
    /* 開始ルーチンが戻った = そのコードで ExitThread。 */
    thread_exit_current((uint32_t)r->r10);
    return 0;
}

/* ---- 同期オブジェクトとハンドル ---- */

static pe_sync_obj *sync_of(uint64_t h) {
    if (h < PE_SYNC_HANDLE_BASE ||
        h >= PE_SYNC_HANDLE_BASE + PE_MAX_SYNC_OBJS) {
        return NULL;
    }
    pe_sync_obj *o = &g_sync[h - PE_SYNC_HANDLE_BASE];
    return o->used ? o : NULL;
}

static uint64_t sync_alloc(pe_sync_obj **out) {
    for (int i = 0; i < PE_MAX_SYNC_OBJS; i++) {
        if (!g_sync[i].used) {
            memset(&g_sync[i], 0, sizeof(g_sync[i]));
            g_sync[i].used = 1;
            g_sync[i].owner = -1;
            *out = &g_sync[i];
            return PE_SYNC_HANDLE_BASE + (uint64_t)i;
        }
    }
    return 0;
}

/* ハンドルが指すスレッドのスロット。擬似ハンドル
 * (GetCurrentThread) は現スレッドに解決する。 */
static int sync_thread_slot(uint64_t h) {
    if (h == PE_PSEUDO_THREAD_HANDLE) {
        return g_thread_cur;
    }
    pe_sync_obj *o = sync_of(h);
    if (o == NULL || o->kind != SYNC_THREAD) {
        return -1;
    }
    return o->thread_slot;
}

/* CloseHandle 用: 同期ハンドルなら閉じて 1。スレッド
 * ハンドルを閉じてもスレッド自体は終わらない。 */
static int sync_close(uint64_t h) {
    pe_sync_obj *o = sync_of(h);
    if (o == NULL) {
        return 0;
    }
    o->used = 0;
    return 1;
}

/* slot から見てオブジェクトがシグナル状態か (副作用
 * なし)。 */
static int sync_signaled(const pe_sync_obj *o, int slot) {
    switch (o->kind) {
    case SYNC_EVENT:
        return o->signaled;
    case SYNC_MUTEX:
        return o->owner == -1 || o->owner == slot;
    case SYNC_THREAD:
        return g_threads[o->thread_slot].state == THR_EXITED;
    default:
        return 0;
    }
}

/* 待ちの成功時に副作用を適用する (ミューテックスの
 * 取得、自動リセットイベントの消費)。 */
static void sync_consume(pe_sync_obj *o, int slot) {
    if (o->kind == SYNC_MUTEX) {
        if (o->owner == -1) {
            o->owner = slot;
            o->recursion = 1;
        } else if (o->owner == slot) {
            o->recursion++;
        }
    } else if (o->kind == SYNC_EVENT && !o->manual_reset) {
        o->signaled = 0;
    }
}

/* ---- CriticalSection のホスト側所有表 ---- */

static pe_cs_ent *cs_find(uint64_t addr) {
    for (int i = 0; i < PE_MAX_CS; i++) {
        if (g_cs_tab[i].used && g_cs_tab[i].addr == addr) {
            return &g_cs_tab[i];
        }
    }
    return NULL;
}

static pe_cs_ent *cs_find_or_create(uint64_t addr) {
    pe_cs_ent *e = cs_find(addr);
    if (e != NULL) {
        return e;
    }
    for (int i = 0; i < PE_MAX_CS; i++) {
        if (!g_cs_tab[i].used) {
            g_cs_tab[i].used = 1;
            g_cs_tab[i].addr = addr;
            g_cs_tab[i].owner = -1;
            g_cs_tab[i].recursion = 0;
            return &g_cs_tab[i];
        }
    }
    return NULL;
}

/* ゲスト側の構造体 (LockCount / RecursionCount /
 * OwningThread) を所有表に合わせて書き直す。LockCount
 * は実物の慣習 (空き = -1、所有 = 再入数 - 1) に寄せる。 */
static void cs_write_guest(uint64_t addr, const pe_cs_ent *e) {
    if (!compat_ptr_ok(addr, 40)) {
        return;
    }
    uint8_t *cs = (uint8_t *)(uintptr_t)addr;
    *(int32_t *)(cs + 8) =
        (e->owner >= 0) ? e->recursion - 1 : -1;
    *(int32_t *)(cs + 12) = (e->owner >= 0) ? e->recursion : 0;
    *(uint64_t *)(cs + 16) =
        (e->owner >= 0) ? (uint64_t)thr_tid(e->owner) : 0;
}

/* ---- 待ちの評価 ----
 * handles の集合が slot に対して満たされているか。
 * apply != 0 なら成功の副作用も適用する。満たされて
 * いれば 1 を返し *result に WAIT_OBJECT_0 + 添字
 * (wait_all のときは 0) を入れる。 */
static int wait_eval(const uint64_t *handles, int count, int all,
                     int slot, int apply, uint64_t *result) {
    if (all) {
        for (int i = 0; i < count; i++) {
            pe_sync_obj *o = sync_of(handles[i]);
            int sig;
            if (handles[i] == PE_PSEUDO_THREAD_HANDLE) {
                sig = (g_threads[slot].state == THR_EXITED);
            } else if (o == NULL) {
                sig = 0;
            } else {
                sig = sync_signaled(o, slot);
            }
            if (!sig) {
                return 0;
            }
        }
        if (apply) {
            for (int i = 0; i < count; i++) {
                pe_sync_obj *o = sync_of(handles[i]);
                if (o != NULL) {
                    sync_consume(o, slot);
                }
            }
        }
        *result = 0;
        return 1;
    }
    for (int i = 0; i < count; i++) {
        pe_sync_obj *o = sync_of(handles[i]);
        int sig;
        if (handles[i] == PE_PSEUDO_THREAD_HANDLE) {
            sig = (g_threads[slot].state == THR_EXITED);
        } else if (o == NULL) {
            sig = 0;
        } else {
            sig = sync_signaled(o, slot);
        }
        if (sig) {
            if (apply && o != NULL) {
                sync_consume(o, slot);
            }
            *result = (uint64_t)i;
            return 1;
        }
    }
    return 0;
}

/* BLOCKED スレッド 1 つの待ちが解けたか (副作用の適用
 * 込み)。解けていれば wake_result を埋めて 1。 */
static int thread_wait_satisfied(pe_thread *t, int slot) {
    uint64_t res = 0;
    if (t->wait_kind == WAITK_SLEEP) {
        if ((int32_t)(thr_tick() - t->deadline) >= 0) {
            t->wake_result = 0;
            return 1;
        }
        return 0;
    }
    if (t->wait_kind == WAITK_OBJECTS) {
        if (wait_eval(t->wait_handles, t->wait_count,
                      t->wait_all, slot, 0, &res)) {
            wait_eval(t->wait_handles, t->wait_count,
                      t->wait_all, slot, 1, &res);
            t->wake_result = res;
            return 1;
        }
    }
    if (t->wait_kind == WAITK_CS) {
        pe_cs_ent *e = cs_find(t->wait_cs);
        if (e != NULL &&
            (e->owner == -1 || e->owner == slot)) {
            e->owner = slot;
            e->recursion = 1;
            cs_write_guest(t->wait_cs, e);
            t->wake_result = 0;
            return 1;
        }
    }
    if (t->has_deadline &&
        (int32_t)(thr_tick() - t->deadline) >= 0) {
        t->wake_result = WAIT_TIMEOUT_VAL;
        return 1;
    }
    return 0;
}

/* ---- スレッドの作成 (CreateThread と _beginthread 系の
 * 共通処理)。ハンドルを返す (失敗は 0 + g_last_error)。 */
static uint64_t thread_create(uint64_t start, uint64_t arg,
                              int suspended, int crt_thread,
                              uint32_t *tid_out) {
    int slot = -1;
    for (int i = 1; i < PE_MAX_THREADS; i++) {
        if (g_threads[i].state == THR_FREE) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        g_last_error = 8; /* 領域不足 */
        return 0;
    }
    pe_sync_obj *o = NULL;
    uint64_t h = sync_alloc(&o);
    if (h == 0) {
        g_last_error = 8;
        return 0;
    }
    pe_thread *t = &g_threads[slot];
    memset(t, 0, sizeof(*t));
    t->state = THR_NEW;
    t->start_fn = start;
    t->start_arg = arg;
    t->suspend_count = suspended ? 1 : 0;
    t->crt_thread = crt_thread;
    o->kind = SYNC_THREAD;
    o->thread_slot = slot;
    g_thread_any = 1;
    if (tid_out != NULL) {
        *tid_out = (uint32_t)thr_tid(slot);
    }
    return h;
}

/* ---- ランナーとの受け渡し (pe.h の契約) ---- */

void pe_thread_note_yield(const uint64_t *frame) {
    if (g_thread_pending == PE_THR_SWITCH) {
        pe_thread *t = &g_threads[g_thread_cur];
        memcpy(t->frame, frame, sizeof(t->frame));
        /* 状態は待ち側が BLOCKED に設定済み。 */
    }
    /* PE_THR_EXITED の文脈は捨てる。 */
    g_thread_pending = PE_THR_NONE;
}

int pe_thread_pick(pe_thread_pick_result *out) {
    memset(out, 0, sizeof(*out));
    /* 1. 解けた待ちと期限切れを READY へ移す。 */
    for (int s = 0; s < PE_MAX_THREADS; s++) {
        pe_thread *t = &g_threads[s];
        if (t->state != THR_BLOCKED) {
            continue;
        }
        if (thread_wait_satisfied(t, s)) {
            t->state = THR_READY;
            t->wait_kind = WAITK_NONE;
        }
    }
    /* 2. 現在の次のスロットから輪番で探す。 */
    for (int k = 1; k <= PE_MAX_THREADS; k++) {
        int s = (g_thread_cur + k) % PE_MAX_THREADS;
        pe_thread *t = &g_threads[s];
        if (t->suspend_count > 0) {
            continue;
        }
        if (t->state == THR_NEW) {
            t->state = THR_RUNNING;
            g_thread_cur = s;
            out->kind = PE_THR_PICK_START;
            out->slot = s;
            out->start_fn = t->start_fn;
            out->start_arg = t->start_arg;
            return out->kind;
        }
        if (t->state == THR_READY) {
            t->state = THR_RUNNING;
            g_thread_cur = s;
            memcpy(out->frame, t->frame, sizeof(out->frame));
            out->frame[0] = t->wake_result;
            out->kind = PE_THR_PICK_RESUME;
            out->slot = s;
            return out->kind;
        }
    }
    /* 3. 動けるものが無い: 期限付きの待ちがあれば
     * SLEEP、無期限の待ちだけが残れば DEADLOCK、
     * 全て終わっていれば ALL_DONE。 */
    int any_alive = 0;
    int has_rem = 0;
    uint32_t best = 0;
    uint32_t now = thr_tick();
    for (int s = 0; s < PE_MAX_THREADS; s++) {
        pe_thread *t = &g_threads[s];
        if (t->state == THR_NEW || t->state == THR_READY) {
            any_alive = 1; /* 停止中で再開待ち */
        }
        if (t->state != THR_BLOCKED) {
            continue;
        }
        any_alive = 1;
        if (t->has_deadline || t->wait_kind == WAITK_SLEEP) {
            int32_t rem = (int32_t)(t->deadline - now);
            if (rem < 0) {
                rem = 0;
            }
            if (!has_rem || (uint32_t)rem < best) {
                best = (uint32_t)rem;
                has_rem = 1;
            }
        }
    }
    if (has_rem) {
        out->kind = PE_THR_PICK_SLEEP;
        out->sleep_ms = (best > 250) ? 250 : best;
        if (out->sleep_ms == 0) {
            out->sleep_ms = 1;
        }
        return out->kind;
    }
    if (any_alive) {
        out->kind = PE_THR_PICK_DEADLOCK;
        return out->kind;
    }
    out->kind = PE_THR_PICK_ALL_DONE;
    out->exit_code = (g_threads[0].state == THR_EXITED)
                         ? g_threads[0].exit_code
                         : g_thread_last_exit;
    return out->kind;
}

/* ---- Win32 / CRT への公開ディスパッチ ----
 * 戻り値: 処理したら 1 (*out に結果)。待ちに入った
 * 呼び出しの *out は捨てられる。 */
static int thread_dispatch(const char *fn, compat_regs *r,
                           int64_t *out) {
    if (strcmp(fn, "CreateThread") == 0) {
        uint32_t flags = (uint32_t)stack_arg(r, 5);
        uint64_t tid_ptr = stack_arg(r, 6);
        if ((flags & ~4u) != 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        uint32_t tid = 0;
        uint64_t h = thread_create(r->r8, r->r9,
                                   (flags & 4u) != 0, 0, &tid);
        if (h != 0 && tid_ptr != 0) {
            guest_write_u32(tid_ptr, tid);
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "ExitThread") == 0) {
        thread_exit_current((uint32_t)r->rcx);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "GetExitCodeThread") == 0) {
        int slot = sync_thread_slot(r->rcx);
        if (slot < 0 || !compat_ptr_ok(r->rdx, 4)) {
            g_last_error = 6;
            *out = 0;
            return 1;
        }
        uint32_t v = (g_threads[slot].state == THR_EXITED)
                         ? (uint32_t)g_threads[slot].exit_code
                         : STILL_ACTIVE_VAL;
        guest_write_u32(r->rdx, v);
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "GetCurrentThread") == 0) {
        *out = (int64_t)PE_PSEUDO_THREAD_HANDLE;
        return 1;
    }
    if (strcmp(fn, "SuspendThread") == 0) {
        int slot = sync_thread_slot(r->rcx);
        if (slot < 0) {
            g_last_error = 6;
            *out = -1;
            return 1;
        }
        int prev = g_threads[slot].suspend_count;
        if (g_threads[slot].state != THR_EXITED) {
            g_threads[slot].suspend_count = prev + 1;
        }
        *out = prev;
        return 1;
    }
    if (strcmp(fn, "ResumeThread") == 0) {
        int slot = sync_thread_slot(r->rcx);
        if (slot < 0) {
            g_last_error = 6;
            *out = -1;
            return 1;
        }
        int prev = g_threads[slot].suspend_count;
        if (prev > 0) {
            g_threads[slot].suspend_count = prev - 1;
        }
        *out = prev;
        return 1;
    }
    if (strcmp(fn, "CreateEventA") == 0) {
        if (r->r9 != 0) { /* 名前付きは未対応 */
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        pe_sync_obj *o = NULL;
        uint64_t h = sync_alloc(&o);
        if (h == 0) {
            g_last_error = 8;
            *out = 0;
            return 1;
        }
        o->kind = SYNC_EVENT;
        o->manual_reset = (r->rdx != 0);
        o->signaled = (r->r8 != 0);
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "SetEvent") == 0 ||
        strcmp(fn, "ResetEvent") == 0) {
        pe_sync_obj *o = sync_of(r->rcx);
        if (o == NULL || o->kind != SYNC_EVENT) {
            g_last_error = 6;
            *out = 0;
            return 1;
        }
        o->signaled = (fn[0] == 'S');
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "CreateMutexA") == 0) {
        if (r->r8 != 0) { /* 名前付きは未対応 */
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        pe_sync_obj *o = NULL;
        uint64_t h = sync_alloc(&o);
        if (h == 0) {
            g_last_error = 8;
            *out = 0;
            return 1;
        }
        o->kind = SYNC_MUTEX;
        if (r->rdx != 0) {
            o->owner = g_thread_cur;
            o->recursion = 1;
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "ReleaseMutex") == 0) {
        pe_sync_obj *o = sync_of(r->rcx);
        if (o == NULL || o->kind != SYNC_MUTEX) {
            g_last_error = 6;
            *out = 0;
            return 1;
        }
        if (o->owner != g_thread_cur) {
            g_last_error = 288; /* ERROR_NOT_OWNER */
            *out = 0;
            return 1;
        }
        o->recursion--;
        if (o->recursion <= 0) {
            o->recursion = 0;
            o->owner = -1;
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "WaitForSingleObject") == 0 ||
        strcmp(fn, "WaitForMultipleObjects") == 0) {
        uint64_t handles[PE_WAIT_MAX];
        int count;
        int all = 1;
        uint32_t timeout;
        if (fn[7] == 'S') { /* WaitForSingleObject */
            handles[0] = r->rcx;
            count = 1;
            timeout = (uint32_t)r->rdx;
        } else {
            count = (int)(uint32_t)r->rcx;
            timeout = (uint32_t)r->r9;
            all = (r->r8 != 0);
            if (count <= 0 || count > PE_WAIT_MAX ||
                !compat_ptr_ok(r->rdx,
                               (size_t)count * 8)) {
                g_last_error = 87;
                *out = (int64_t)WAIT_FAILED_VAL;
                return 1;
            }
            const uint64_t *src =
                (const uint64_t *)(uintptr_t)r->rdx;
            for (int i = 0; i < count; i++) {
                handles[i] = src[i];
            }
        }
        /* 全ハンドルが同期オブジェクト (または擬似
         * スレッドハンドル) であることを先に確かめる。
         * ファイル等のハンドルへの待ちは未対応で、
         * 可視に失敗する。 */
        for (int i = 0; i < count; i++) {
            if (handles[i] == PE_PSEUDO_THREAD_HANDLE) {
                continue;
            }
            if (sync_of(handles[i]) == NULL) {
                g_last_error = 6;
                *out = (int64_t)WAIT_FAILED_VAL;
                return 1;
            }
        }
        uint64_t res = 0;
        if (wait_eval(handles, count, all, g_thread_cur, 0,
                      &res)) {
            wait_eval(handles, count, all, g_thread_cur, 1,
                      &res);
            *out = (int64_t)res;
            return 1;
        }
        if (timeout == 0) {
            *out = WAIT_TIMEOUT_VAL;
            return 1;
        }
        pe_thread *t = &g_threads[g_thread_cur];
        t->wait_kind = WAITK_OBJECTS;
        t->wait_count = count;
        t->wait_all = all;
        for (int i = 0; i < count; i++) {
            t->wait_handles[i] = handles[i];
        }
        t->has_deadline = (timeout != 0xFFFFFFFFu);
        t->deadline = thr_tick() + timeout;
        t->state = THR_BLOCKED;
        thread_request_switch();
        *out = 0;
        return 1;
    }
    return 0;
}

/* Sleep の協調版 (スレッドが存在するときだけ使う)。
 * 戻り値: 処理したら 1。 */
static int thread_sleep(uint32_t ms) {
    if (!g_thread_any) {
        return 0;
    }
    pe_thread *t = &g_threads[g_thread_cur];
    t->wait_kind = WAITK_SLEEP;
    t->has_deadline = 1;
    t->deadline = thr_tick() + ms;
    t->state = THR_BLOCKED;
    thread_request_switch();
    return 1;
}

static int *crt_errno_ptr(void) {
    uint64_t base = crtdata_va();
    if (base == 0) {
        return NULL;
    }
    return (int *)(uintptr_t)(base + PE_CRT_OFF_ERRNO);
}

static void crt_set_errno(int v) {
    int *p = crt_errno_ptr();
    if (p != NULL) {
        *p = v;
    }
}

static int crt_get_errno(void) {
    int *p = crt_errno_ptr();
    return (p != NULL) ? *p : 0;
}

/* FILE* (ゲストアドレス) と添字の相互変換。 */
static uint64_t crt_file_va(int idx) {
    return crtdata_va() + PE_CRT_OFF_IOB +
           (uint64_t)idx * PE_CRT_IOB_SIZE;
}

static int crt_file_index(uint64_t fp, int want_raw) {
    uint64_t base = crtdata_va();
    if (base == 0 || fp < base + PE_CRT_OFF_IOB) {
        return -1;
    }
    uint64_t d = fp - (base + PE_CRT_OFF_IOB);
    if ((d % PE_CRT_IOB_SIZE) != 0) {
        return -1;
    }
    int idx = (int)(d / PE_CRT_IOB_SIZE);
    if (idx < 0 || idx >= PE_CRT_IOB_COUNT ||
        !g_crt_stdio[idx].used ||
        (g_crt_stdio[idx].raw && !want_raw)) {
        return -1;
    }
    return idx;
}

/* ---- ゲスト可変引数 ---- */

/* レジスタ渡し (printf 等): first は最初の可変引数の
 * 通し番号 (1 = rcx の引数)。 */
typedef struct {
    compat_regs *r;
    int first;
    int n;
} gva_regs_ctx;

static uint64_t gva_regs_next(void *ctx) {
    gva_regs_ctx *v = (gva_regs_ctx *)ctx;
    int overall = v->first + v->n;
    v->n++;
    if (overall == 2) {
        return v->r->rdx;
    }
    if (overall == 3) {
        return v->r->r8;
    }
    if (overall == 4) {
        return v->r->r9;
    }
    return stack_arg(v->r, overall);
}

/* va_list 渡し (vprintf 等): ゲストメモリ上の並び。 */
typedef struct {
    uint64_t base;
    int n;
} gva_mem_ctx;

static uint64_t gva_mem_next(void *ctx) {
    gva_mem_ctx *v = (gva_mem_ctx *)ctx;
    uint64_t at = v->base + (uint64_t)v->n * 8;
    v->n++;
    if (!compat_ptr_ok(at, 8)) {
        return 0;
    }
    return *(const uint64_t *)(uintptr_t)at;
}

typedef struct {
    uint64_t (*next)(void *ctx);
    void *ctx;
} gva;

/* ---- 文字コード変換 ---- */

/* UTF-8 の 1 文字を読む。不正なバイトは U+FFFD として
 * 1 バイト進む。戻り値はコードポイント、*used は
 * 消費バイト数。 */
static uint32_t utf8_next(const uint8_t *s, size_t len,
                          size_t *used) {
    if (len == 0) {
        *used = 0;
        return 0;
    }
    uint8_t b = s[0];
    if (b < 0x80) {
        *used = 1;
        return b;
    }
    int need;
    uint32_t cp;
    if ((b & 0xE0) == 0xC0) {
        need = 2;
        cp = b & 0x1F;
    } else if ((b & 0xF0) == 0xE0) {
        need = 3;
        cp = b & 0x0F;
    } else if ((b & 0xF8) == 0xF0) {
        need = 4;
        cp = b & 0x07;
    } else {
        *used = 1;
        return 0xFFFD;
    }
    if ((size_t)need > len) {
        *used = 1;
        return 0xFFFD;
    }
    for (int i = 1; i < need; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *used = 1;
            return 0xFFFD;
        }
        cp = (cp << 6) | (uint32_t)(s[i] & 0x3F);
    }
    *used = (size_t)need;
    return cp;
}

static size_t utf8_encode(uint32_t cp, uint8_t *out) {
    if (cp < 0x80) {
        out[0] = (uint8_t)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (uint8_t)(0xC0 | (cp >> 6));
        out[1] = (uint8_t)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (uint8_t)(0xE0 | (cp >> 12));
        out[1] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (uint8_t)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (uint8_t)(0xF0 | (cp >> 18));
    out[1] = (uint8_t)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (uint8_t)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (uint8_t)(0x80 | (cp & 0x3F));
    return 4;
}

/* UTF-16 の 1 文字を読む (サロゲート対対応)。孤立
 * サロゲートは U+FFFD。 */
static uint32_t utf16_next(const uint16_t *s, size_t len,
                           size_t *used) {
    if (len == 0) {
        *used = 0;
        return 0;
    }
    uint16_t u = s[0];
    if (u >= 0xD800 && u <= 0xDBFF) {
        if (len >= 2 && s[1] >= 0xDC00 && s[1] <= 0xDFFF) {
            *used = 2;
            return 0x10000 +
                   (((uint32_t)u - 0xD800) << 10) +
                   ((uint32_t)s[1] - 0xDC00);
        }
        *used = 1;
        return 0xFFFD;
    }
    if (u >= 0xDC00 && u <= 0xDFFF) {
        *used = 1;
        return 0xFFFD;
    }
    *used = 1;
    return u;
}

static size_t utf16_encode(uint32_t cp, uint16_t *out) {
    if (cp < 0x10000) {
        out[0] = (uint16_t)cp;
        return 1;
    }
    cp -= 0x10000;
    out[0] = (uint16_t)(0xD800 + (cp >> 10));
    out[1] = (uint16_t)(0xDC00 + (cp & 0x3FF));
    return 2;
}

/* SJIS_map (charset_tables.h) は (SJIS コード << 16) |
 * コードポイントの列で、コードの昇順。 */
static uint32_t sjis_lookup(uint16_t code) {
    size_t lo = 0;
    size_t hi = sizeof(SJIS_map) / sizeof(SJIS_map[0]);
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        uint16_t c = (uint16_t)(SJIS_map[mid] >> 16);
        if (c == code) {
            return SJIS_map[mid] & 0xFFFF;
        }
        if (c < code) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return 0;
}

static uint32_t sjis_next(const uint8_t *s, size_t len,
                          size_t *used) {
    if (len == 0) {
        *used = 0;
        return 0;
    }
    uint8_t b = s[0];
    if (b < 0x80) {
        *used = 1;
        return b;
    }
    if (b >= 0xA1 && b <= 0xDF) {
        *used = 1;
        return 0xFF61 + (uint32_t)(b - 0xA1);
    }
    if ((b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC)) {
        if (len < 2) {
            *used = 1;
            return 0xFFFD;
        }
        uint16_t code = (uint16_t)((b << 8) | s[1]);
        uint32_t cp = sjis_lookup(code);
        *used = 2;
        return (cp != 0) ? cp : 0xFFFD;
    }
    *used = 1;
    return 0xFFFD;
}

/* コードポイントを SJIS へ書く。変換できなければ 0。 */
static size_t sjis_encode(uint32_t cp, uint8_t *out) {
    if (cp == 0x00A5) { /* 円記号は 0x5C と同じ場所 */
        out[0] = 0x5C;
        return 1;
    }
    if (cp == 0x203E) {
        out[0] = 0x7E;
        return 1;
    }
    if (cp < 0x80) {
        out[0] = (uint8_t)cp;
        return 1;
    }
    if (cp >= 0xFF61 && cp <= 0xFF9F) {
        out[0] = (uint8_t)(0xA1 + (cp - 0xFF61));
        return 1;
    }
    for (size_t i = 0;
         i < sizeof(SJIS_map) / sizeof(SJIS_map[0]); i++) {
        if ((SJIS_map[i] & 0xFFFF) == cp) {
            uint16_t code = (uint16_t)(SJIS_map[i] >> 16);
            out[0] = (uint8_t)(code >> 8);
            out[1] = (uint8_t)(code & 0xFF);
            return 2;
        }
    }
    return 0;
}

/* 変換の方向 (多バイト側のコードページ)。 */
#define CRT_CP_UTF8 65001
#define CRT_CP_SJIS 932

static int crt_cp_supported(uint32_t cp) {
    return cp == CRT_CP_UTF8 || cp == CRT_CP_SJIS ||
           cp == 0; /* CP_ACP は 932 として扱う */
}

/* 多バイト 1 文字 → コードポイント。 */
static uint32_t crt_mb_next(uint32_t cp, const uint8_t *s,
                            size_t len, size_t *used) {
    if (cp == CRT_CP_UTF8) {
        return utf8_next(s, len, used);
    }
    return sjis_next(s, len, used);
}

/* コードポイント → 多バイト。変換不可は '?' を書いて
 * *replaced を立てる。 */
static size_t crt_mb_encode(uint32_t cp, uint32_t cpage,
                            uint8_t *out, int *replaced) {
    if (cpage == CRT_CP_UTF8) {
        return utf8_encode(cp, out);
    }
    size_t n = sjis_encode(cp, out);
    if (n == 0) {
        out[0] = '?';
        *replaced = 1;
        return 1;
    }
    return n;
}

/* ---- 浮動小数点の 10 進変換 (整数演算のみ) ----
 * カーネルはソフトフロートをリンクしないため、double
 * の正確な 10 進展開を多倍長整数で作る。値 = M x 2^E
 * を、E < 0 では M x 5^(-E) を作って 10^E を掛けた形に
 * 直し、10 進文字列と小数点位置に分解する。展開は
 * 正確なので、丸め (最も近い偶数) も正確に行える。 */
#define BN_LIMBS 48 /* 3072 ビット (M x 5^1074 に十分) */

typedef struct {
    uint64_t w[BN_LIMBS];
} bignum;

static void bn_from_u64(bignum *b, uint64_t v) {
    memset(b, 0, sizeof(*b));
    b->w[0] = v;
}

/* 32 ビットずつに割って計算する (128 ビット除算の
 * ライブラリ呼び出しを避けるため)。 */
static void bn_mul_u32(bignum *b, uint32_t m) {
    uint64_t carry = 0;
    for (int i = 0; i < BN_LIMBS; i++) {
        uint64_t lo = (uint32_t)b->w[i];
        uint64_t hi = b->w[i] >> 32;
        uint64_t p_lo = lo * m + carry;
        uint64_t p_hi = hi * m + (p_lo >> 32);
        b->w[i] = (p_hi << 32) | (uint32_t)p_lo;
        carry = p_hi >> 32;
    }
}

static void bn_shl(bignum *b, int bits) {
    int limbs = bits / 64;
    int rem = bits % 64;
    for (int i = BN_LIMBS - 1; i >= 0; i--) {
        uint64_t v = 0;
        if (i - limbs >= 0) {
            v = b->w[i - limbs] << rem;
            if (rem != 0 && i - limbs - 1 >= 0) {
                v |= b->w[i - limbs - 1] >> (64 - rem);
            }
        }
        b->w[i] = v;
    }
}

/* 10 で割った余りを返し、商で置き換える (基数 2^32
 * の桁として処理し、64 ビット除算だけで済ませる)。 */
static uint32_t bn_divmod10(bignum *b) {
    uint64_t rem = 0;
    for (int i = BN_LIMBS - 1; i >= 0; i--) {
        uint64_t hi = b->w[i] >> 32;
        uint64_t lo = (uint32_t)b->w[i];
        uint64_t cur1 = rem * 4294967296ULL + hi;
        uint64_t q1 = cur1 / 10;
        uint64_t r1 = cur1 % 10;
        uint64_t cur2 = r1 * 4294967296ULL + lo;
        uint64_t q2 = cur2 / 10;
        rem = cur2 % 10;
        b->w[i] = (q1 << 32) | q2;
    }
    return (uint32_t)rem;
}

static int bn_is_zero(const bignum *b) {
    for (int i = 0; i < BN_LIMBS; i++) {
        if (b->w[i] != 0) {
            return 0;
        }
    }
    return 1;
}

/* double のビット列を正確な 10 進展開にする。
 * digits は先頭が 0 でない数字列、*exp10 は
 * 「値 = 0.digits x 10^exp10」の指数。
 * 戻り値: 0 = 有限、1 = inf、2 = nan。 */
#define DBL_DIGITS_MAX 1200
static int dbl_digits(uint64_t bits, char *digits, int *ndig,
                      int *exp10, int *sign) {
    *sign = (int)(bits >> 63);
    int bexp = (int)((bits >> 52) & 0x7FF);
    uint64_t frac = bits & ((1ULL << 52) - 1);
    if (bexp == 0x7FF) {
        return (frac != 0) ? 2 : 1;
    }
    if (bexp == 0 && frac == 0) {
        digits[0] = '0';
        *ndig = 1;
        *exp10 = 1;
        return 0;
    }
    uint64_t mant;
    int e2;
    if (bexp == 0) {
        mant = frac;
        e2 = -1074;
    } else {
        mant = frac | (1ULL << 52);
        e2 = bexp - 1075;
    }
    bignum b;
    bn_from_u64(&b, mant);
    int e10;
    if (e2 >= 0) {
        bn_shl(&b, e2);
        e10 = 0;
    } else {
        for (int i = 0; i < -e2; i++) {
            bn_mul_u32(&b, 5);
        }
        e10 = e2;
    }
    /* 10 進文字列化 (下位桁から集めて反転)。 */
    char rev[DBL_DIGITS_MAX];
    int n = 0;
    while (!bn_is_zero(&b) && n < DBL_DIGITS_MAX) {
        rev[n++] = (char)('0' + (int)bn_divmod10(&b));
    }
    if (n == 0) {
        rev[n++] = '0';
    }
    for (int i = 0; i < n; i++) {
        digits[i] = rev[n - 1 - i];
    }
    *ndig = n;
    *exp10 = n + e10;
    return 0;
}

/* digits を先頭 keep 桁に丸める (最も近い偶数。展開が
 * 正確なので、捨てる側の情報は完全に分かる)。
 * keep <= 0 のときは 0 か 10^exp10 のどちらかになる。 */
static void digits_round(char *digits, int *ndig, int *exp10,
                         int keep) {
    if (keep < 0) {
        digits[0] = '0';
        *ndig = 1;
        *exp10 = 1;
        return;
    }
    if (keep == 0) {
        int up = 0;
        if (digits[0] > '5') {
            up = 1;
        } else if (digits[0] == '5') {
            for (int i = 1; i < *ndig; i++) {
                if (digits[i] != '0') {
                    up = 1;
                    break;
                }
            }
        }
        if (up) {
            digits[0] = '1';
            *ndig = 1;
            *exp10 += 1;
        } else {
            digits[0] = '0';
            *ndig = 1;
            *exp10 = 1;
        }
        return;
    }
    if (*ndig <= keep) {
        return;
    }
    int up = 0;
    if (digits[keep] > '5') {
        up = 1;
    } else if (digits[keep] == '5') {
        int rest = 0;
        for (int i = keep + 1; i < *ndig; i++) {
            if (digits[i] != '0') {
                rest = 1;
                break;
            }
        }
        up = rest || ((digits[keep - 1] - '0') & 1) != 0;
    }
    *ndig = keep;
    if (!up) {
        return;
    }
    int i = keep - 1;
    while (i >= 0 && digits[i] == '9') {
        digits[i] = '0';
        i--;
    }
    if (i < 0) {
        digits[0] = '1';
        *exp10 += 1;
    } else {
        digits[i]++;
    }
}

/* ---- printf 書式化 ---- */

typedef struct {
    void *ctx;
    void (*emit)(void *ctx, const char *data, size_t len);
    int total;
    int error;
} fmt_sink;

static void fmt_write(fmt_sink *s, const char *p, size_t n) {
    if (s->error) {
        return;
    }
    if (n > 0) {
        s->emit(s->ctx, p, n);
    }
    s->total += (int)n;
}

static void fmt_putc(fmt_sink *s, char c) {
    fmt_write(s, &c, 1);
}

static void fmt_pad(fmt_sink *s, char c, int n) {
    char buf[32];
    memset(buf, c, sizeof(buf));
    while (n > 0 && !s->error) {
        int take = (n > 32) ? 32 : n;
        fmt_write(s, buf, (size_t)take);
        n -= take;
    }
}

/* 位置 pos (10^pos の桁) の数字。範囲外は '0'。 */
static char digit_at(const char *digits, int ndig, int exp10,
                     int pos_exp) {
    int i = exp10 - 1 - pos_exp;
    if (i < 0 || i >= ndig) {
        return '0';
    }
    return digits[i];
}

/* 指数部 (e±XX、最低 2 桁) を書く。 */
static void fmt_exp(fmt_sink *s, int exp10, int upper) {
    fmt_putc(s, upper ? 'E' : 'e');
    int ex = exp10 - 1;
    fmt_putc(s, (ex < 0) ? '-' : '+');
    if (ex < 0) {
        ex = -ex;
    }
    if (ex >= 100) {
        fmt_putc(s, (char)('0' + ex / 100));
        ex %= 100;
    }
    fmt_putc(s, (char)('0' + ex / 10));
    fmt_putc(s, (char)('0' + ex % 10));
}

/* 浮動小数 1 個の本体 (符号なし) を書く。kind は
 * 'f' / 'e' / 'g'。負号は *neg_out、有限でない場合は
 * *cls_out (1 = inf、2 = nan) で呼び出し側へ知らせる
 * (符号と幅寄せは呼び出し側が担う)。 */
static void fmt_float(fmt_sink *s, uint64_t bits, int kind,
                      int prec, int alt, int upper,
                      int *neg_out, int *cls_out) {
    char digits[DBL_DIGITS_MAX];
    int ndig = 0, exp10 = 1, sign = 0;
    int cls = dbl_digits(bits, digits, &ndig, &exp10, &sign);
    *neg_out = sign;
    *cls_out = cls;
    if (cls != 0) {
        const char *w = (cls == 1)
                            ? (upper ? "INF" : "inf")
                            : (upper ? "NAN" : "nan");
        fmt_write(s, w, 3);
        return;
    }
    if (kind == 'g') {
        int p = (prec < 0) ? 6 : ((prec == 0) ? 1 : prec);
        digits_round(digits, &ndig, &exp10, p);
        int x = exp10 - 1;
        if (p > x && x >= -4) {
            /* %f 形式 (小数部は p-1-x 桁まで、末尾の
             * ゼロは落とす) */
            int fprec = p - 1 - x;
            if (exp10 <= 0) {
                fmt_putc(s, '0');
            } else {
                for (int i = 0; i < exp10; i++) {
                    fmt_putc(s, digit_at(digits, ndig, exp10,
                                         exp10 - 1 - i));
                }
            }
            int last = 0;
            for (int j = 1; j <= fprec; j++) {
                if (digit_at(digits, ndig, exp10, -j) !=
                    '0') {
                    last = j;
                }
            }
            if (last > 0 || alt) {
                fmt_putc(s, '.');
                for (int j = 1; j <= last; j++) {
                    fmt_putc(s, digit_at(digits, ndig,
                                         exp10, -j));
                }
            }
            return;
        }
        /* %e 形式 (精度 p-1、末尾ゼロを落とす) */
        int eprec = p - 1;
        fmt_putc(s, digits[0]);
        int last = 0;
        for (int j = 1; j <= eprec; j++) {
            char c = (j < ndig) ? digits[j] : '0';
            if (c != '0') {
                last = j;
            }
        }
        if (last > 0 || alt) {
            fmt_putc(s, '.');
            for (int j = 1; j <= last; j++) {
                fmt_putc(s, (j < ndig) ? digits[j] : '0');
            }
        }
        fmt_exp(s, exp10, upper);
        return;
    }
    if (kind == 'e') {
        int ep = (prec < 0) ? 6 : prec;
        digits_round(digits, &ndig, &exp10, ep + 1);
        fmt_putc(s, digits[0]);
        if (ep > 0 || alt) {
            fmt_putc(s, '.');
            for (int j = 1; j <= ep; j++) {
                fmt_putc(s, (j < ndig) ? digits[j] : '0');
            }
        }
        fmt_exp(s, exp10, upper);
        return;
    }
    /* %f */
    int fp = (prec < 0) ? 6 : prec;
    digits_round(digits, &ndig, &exp10, exp10 + fp);
    if (exp10 <= 0) {
        fmt_putc(s, '0');
    } else {
        for (int i = 0; i < exp10; i++) {
            fmt_putc(s, digit_at(digits, ndig, exp10,
                                 exp10 - 1 - i));
        }
    }
    if (fp > 0 || alt) {
        fmt_putc(s, '.');
        for (int j = 1; j <= fp; j++) {
            fmt_putc(s, digit_at(digits, ndig, exp10, -j));
        }
    }
}

/* 長さだけを数える emit (浮動小数の幅寄せ用)。 */
static void fmt_count_emit(void *ctx, const char *data,
                           size_t len) {
    (void)ctx;
    (void)data;
    (void)len;
}

/* 書式 1 個分の解析と出力。戻り値は書いた文字数、
 * 失敗 (不正なポインタ・未対応の変換) は -1。 */
static int fmt_vformat(fmt_sink *sink, uint64_t fmt_ptr,
                       gva *va) {
    size_t flen = guest_strlen(fmt_ptr, 65536);
    if (flen >= 65536) {
        return -1;
    }
    const char *fmt = (const char *)(uintptr_t)fmt_ptr;
    size_t i = 0;
    while (i < flen && !sink->error) {
        if (fmt[i] != '%') {
            size_t j = i;
            while (j < flen && fmt[j] != '%') {
                j++;
            }
            fmt_write(sink, fmt + i, j - i);
            i = j;
            continue;
        }
        i++;
        if (i >= flen) {
            fmt_putc(sink, '%');
            break;
        }
        if (fmt[i] == '%') {
            fmt_putc(sink, '%');
            i++;
            continue;
        }
        int left = 0, plus = 0, space = 0, zero = 0, alt = 0;
        for (;;) {
            char c = fmt[i];
            if (c == '-') {
                left = 1;
            } else if (c == '+') {
                plus = 1;
            } else if (c == ' ') {
                space = 1;
            } else if (c == '0') {
                zero = 1;
            } else if (c == '#') {
                alt = 1;
            } else {
                break;
            }
            i++;
        }
        int width = -1;
        if (i < flen && fmt[i] == '*') {
            width = (int)(uint32_t)va->next(va->ctx);
            i++;
            if (width < 0) {
                left = 1;
                width = -width;
            }
        } else {
            int w = 0, any = 0;
            while (i < flen && fmt[i] >= '0' && fmt[i] <= '9') {
                w = w * 10 + (fmt[i] - '0');
                any = 1;
                i++;
            }
            if (any) {
                width = w;
            }
        }
        int prec = -1;
        if (i < flen && fmt[i] == '.') {
            i++;
            if (i < flen && fmt[i] == '*') {
                prec = (int)(uint32_t)va->next(va->ctx);
                i++;
                if (prec < 0) {
                    prec = -1;
                }
            } else {
                int p = 0;
                while (i < flen && fmt[i] >= '0' &&
                       fmt[i] <= '9') {
                    p = p * 10 + (fmt[i] - '0');
                    i++;
                }
                prec = p;
            }
        }
        /* 長さ修飾: 0 = int、1 = short、2 = char、
         * 3 = long / long long / size_t (どれも 64bit) */
        int lenmod = 0;
        if (i < flen && fmt[i] == 'h') {
            i++;
            if (i < flen && fmt[i] == 'h') {
                lenmod = 2;
                i++;
            } else {
                lenmod = 1;
            }
        } else if (i < flen &&
                   (fmt[i] == 'l' || fmt[i] == 'z' ||
                    fmt[i] == 't' || fmt[i] == 'j')) {
            i++;
            if (fmt[i - 1] == 'l' && i < flen && fmt[i] == 'l') {
                i++;
            }
            lenmod = 3;
        } else if (i < flen && fmt[i] == 'w') {
            i++; /* MSVC の %ws 等はそのまま文字列扱い */
            lenmod = 3;
        }
        if (i >= flen) {
            return -1;
        }
        char conv = fmt[i++];
        if (conv == 'd' || conv == 'i' || conv == 'u' ||
            conv == 'x' || conv == 'X' || conv == 'o') {
            uint64_t raw = va->next(va->ctx);
            int neg = 0;
            uint64_t mag;
            if (conv == 'd' || conv == 'i') {
                int64_t sv;
                if (lenmod == 3) {
                    sv = (int64_t)raw;
                } else if (lenmod == 1) {
                    sv = (int16_t)raw;
                } else if (lenmod == 2) {
                    sv = (int8_t)raw;
                } else {
                    sv = (int32_t)raw;
                }
                neg = (sv < 0);
                mag = neg ? (uint64_t)(-(sv + 1)) + 1
                          : (uint64_t)sv;
            } else {
                if (lenmod == 3) {
                    mag = raw;
                } else if (lenmod == 1) {
                    mag = (uint16_t)raw;
                } else if (lenmod == 2) {
                    mag = (uint8_t)raw;
                } else {
                    mag = (uint32_t)raw;
                }
            }
            int base = (conv == 'o') ? 8
                                     : ((conv == 'x' ||
                                         conv == 'X')
                                            ? 16
                                            : 10);
            char num[24];
            int nn = 0;
            uint64_t m = mag;
            if (m == 0) {
                if (prec != 0) {
                    num[nn++] = '0';
                }
            }
            while (m != 0) {
                int dgt = (int)(m % (uint64_t)base);
                num[nn++] = (char)(dgt < 10
                                       ? '0' + dgt
                                       : ((conv == 'X')
                                              ? 'A'
                                              : 'a') +
                                             dgt - 10);
                m /= (uint64_t)base;
            }
            /* num は逆順。精度は最小桁数。 */
            int digits_n = nn;
            int zeros = (prec > digits_n) ? prec - digits_n : 0;
            const char *prefix = "";
            int prefix_n = 0;
            char signc = 0;
            if (conv == 'd' || conv == 'i') {
                if (neg) {
                    signc = '-';
                } else if (plus) {
                    signc = '+';
                } else if (space) {
                    signc = ' ';
                }
            }
            if (alt && (conv == 'x' || conv == 'X') &&
                mag != 0) {
                prefix = (conv == 'x') ? "0x" : "0X";
                prefix_n = 2;
            }
            if (alt && conv == 'o' && zeros == 0 &&
                (nn == 0 || num[nn - 1] != '0')) {
                zeros = 1;
            }
            int body = (signc ? 1 : 0) + prefix_n + zeros +
                       digits_n;
            int padn = (width > body) ? width - body : 0;
            if (!left && !(zero && prec < 0)) {
                fmt_pad(sink, ' ', padn);
                padn = 0;
            }
            if (signc) {
                fmt_putc(sink, signc);
            }
            if (prefix_n) {
                fmt_write(sink, prefix, 2);
            }
            if (!left && zero && prec < 0) {
                fmt_pad(sink, '0', padn);
                padn = 0;
            }
            fmt_pad(sink, '0', zeros);
            for (int k = nn - 1; k >= 0; k--) {
                fmt_putc(sink, num[k]);
            }
            if (left) {
                fmt_pad(sink, ' ', padn);
            }
            continue;
        }
        if (conv == 'c') {
            char ch = (char)(uint8_t)va->next(va->ctx);
            int padn = (width > 1) ? width - 1 : 0;
            if (!left) {
                fmt_pad(sink, ' ', padn);
            }
            fmt_putc(sink, ch);
            if (left) {
                fmt_pad(sink, ' ', padn);
            }
            continue;
        }
        if (conv == 's') {
            uint64_t sp = va->next(va->ctx);
            if (sp == 0) {
                /* NULL は実物の慣行で "(null)" と出す。
                 * ホスト側のリテラルを emit へ渡す (sink
                 * の emit はディスパッチ文脈で読む)。 */
                size_t nl = 6;
                if (prec >= 0 && (size_t)prec < nl) {
                    nl = (size_t)prec;
                }
                int padn = (width > (int)nl)
                               ? width - (int)nl
                               : 0;
                if (!left) {
                    fmt_pad(sink, ' ', padn);
                }
                fmt_write(sink, "(null)", nl);
                if (left) {
                    fmt_pad(sink, ' ', padn);
                }
                continue;
            }
            size_t cap = (prec >= 0) ? (size_t)prec : 1048576;
            size_t nl = guest_strlen(sp, cap);
            if (nl >= 1048576) {
                return -1; /* 終端の無い文字列 */
            }
            int padn = (width > (int)nl) ? width - (int)nl
                                         : 0;
            if (!left) {
                fmt_pad(sink, ' ', padn);
            }
            fmt_write(sink, (const char *)(uintptr_t)sp, nl);
            if (left) {
                fmt_pad(sink, ' ', padn);
            }
            continue;
        }
        if (conv == 'p') {
            uint64_t v = va->next(va->ctx);
            char pb[17];
            for (int k = 0; k < 16; k++) {
                int dgt = (int)((v >> ((15 - k) * 4)) & 0xF);
                pb[k] = (char)(dgt < 10 ? '0' + dgt
                                        : 'A' + dgt - 10);
            }
            pb[16] = '\0';
            int padn = (width > 16) ? width - 16 : 0;
            if (!left) {
                fmt_pad(sink, (zero ? '0' : ' '), padn);
            }
            fmt_write(sink, pb, 16);
            if (left) {
                fmt_pad(sink, ' ', padn);
            }
            continue;
        }
        if (conv == 'n') {
            uint64_t np = va->next(va->ctx);
            if (np == 0 || !compat_ptr_ok(np, 8)) {
                return -1;
            }
            if (lenmod == 2) {
                *(int8_t *)(uintptr_t)np =
                    (int8_t)sink->total;
            } else if (lenmod == 1) {
                *(int16_t *)(uintptr_t)np =
                    (int16_t)sink->total;
            } else if (lenmod == 3) {
                *(int64_t *)(uintptr_t)np = sink->total;
            } else {
                *(int32_t *)(uintptr_t)np = sink->total;
            }
            continue;
        }
        if (conv == 'f' || conv == 'F' || conv == 'e' ||
            conv == 'E' || conv == 'g' || conv == 'G') {
            uint64_t bits = va->next(va->ctx);
            int kind = (conv == 'f' || conv == 'F')
                           ? 'f'
                           : (conv == 'e' || conv == 'E')
                                 ? 'e'
                                 : 'g';
            int upper = (conv == 'F' || conv == 'E' ||
                         conv == 'G');
            /* 符号と幅寄せのため、まず長さだけ数える。 */
            fmt_sink counter;
            counter.ctx = NULL;
            counter.emit = fmt_count_emit;
            counter.total = 0;
            counter.error = 0;
            int neg = 0, cls = 0;
            fmt_float(&counter, bits, kind, prec, alt,
                      upper, &neg, &cls);
            char signc = neg ? '-'
                             : (plus ? '+'
                                     : (space ? ' ' : 0));
            int body = counter.total + (signc ? 1 : 0);
            int padn = (width > body) ? width - body : 0;
            /* inf / nan にはゼロ詰めをしない */
            int zpad = zero && cls == 0;
            if (!left && !zpad) {
                fmt_pad(sink, ' ', padn);
                padn = 0;
            }
            if (signc) {
                fmt_putc(sink, signc);
            }
            if (!left && zpad) {
                fmt_pad(sink, '0', padn);
                padn = 0;
            }
            fmt_float(sink, bits, kind, prec, alt, upper,
                      &neg, &cls);
            if (left) {
                fmt_pad(sink, ' ', padn);
            }
            continue;
        }
        return -1; /* 未対応の変換指定 */
    }
    return sink->error ? -1 : sink->total;
}

/* ---- CRT: ファイル / ストリーム ---- */

/* pe_file への位置つき書き込み (追記・シーク上書き・
 * 隙間ゼロ埋め)。ホスト側ポインタ版。戻り値は書けた
 * バイト数、-1 は容量上限。 */
static int64_t crt_file_write_host(pe_file *f,
                                   const uint8_t *src,
                                   size_t len) {
    size_t pos = f->append ? f->wlen : f->off;
    if (pos > PE_FILE_WBUF_MAX) {
        return -1;
    }
    uint64_t take = len;
    if ((uint64_t)pos + take > (uint64_t)PE_FILE_WBUF_MAX) {
        take = (uint64_t)(PE_FILE_WBUF_MAX - pos);
    }
    if (take > 0 || pos > f->wlen) {
        if (!pe_file_reserve(f, pos + (size_t)take)) {
            return -1;
        }
        uint8_t *dst = (uint8_t *)(uintptr_t)f->wbuf;
        if (pos > f->wlen) {
            memset(dst + f->wlen, 0, pos - f->wlen);
            f->wlen = pos;
        }
        if (take > 0) {
            memcpy(dst + pos, src, (size_t)take);
        }
        if (pos + (size_t)take > f->wlen) {
            f->wlen = pos + (size_t)take;
        }
        f->size = f->wlen;
    }
    f->off = pos + (size_t)take;
    return (int64_t)take;
}

/* ゲストポインタ版 (検証つき)。-2 はポインタ不正。 */
static int64_t crt_file_write(pe_file *f, uint64_t src,
                              size_t len) {
    if (!compat_ptr_ok(src, len)) {
        return -2;
    }
    return crt_file_write_host(
        f, (const uint8_t *)(uintptr_t)src, len);
}

/* pe_file からの読み出し。-1 はエラー (書き専用含む)、
 * -2 はポインタ不正。 */
static int64_t crt_file_read(pe_file *f, uint64_t dst,
                             size_t len) {
    if (!compat_ptr_ok(dst, len)) {
        return -2;
    }
    const uint8_t *src;
    size_t total;
    if (f->wbuf != 0 || f->write_mode == 2) {
        src = (const uint8_t *)(uintptr_t)f->wbuf;
        total = f->wlen;
    } else if (f->write_mode != 0) {
        return -1;
    } else {
        src = (const uint8_t *)f->data;
        total = f->size;
    }
    size_t avail = (f->off < total) ? total - f->off : 0;
    size_t take = len < avail ? len : avail;
    if (take > 0) {
        memcpy((void *)(uintptr_t)dst, src + f->off, take);
    }
    f->off += take;
    return (int64_t)take;
}

/* ストリーム (FILE) への生読み書き。st->fd が 0/1/2
 * ならコンソール、それ以外は pe_file のハンドル。
 * 戻り値は実際に移したバイト数、-1 はエラー。 */
static int64_t crt_stream_read(crt_stdio *st, uint64_t dst,
                               size_t len) {
    if (st->fd <= 2) {
        if (st->fd != 0) {
            return -1; /* 出力専用 */
        }
        /* 標準入力: 文脈の read_in (行編集つき) へ
         * そのまま委ねる。 */
        if (g_pe_io.io == NULL ||
            g_pe_io.io->read_in == NULL ||
            !compat_ptr_ok(dst, len)) {
            return -1;
        }
        int r = g_pe_io.io->read_in(
            (char *)(uintptr_t)dst, len);
        return (r > 0) ? r : 0;
    }
    pe_file *f = pe_file_of(st->fd);
    if (f == NULL) {
        return -1;
    }
    return crt_file_read(f, dst, len);
}

static int64_t crt_stream_write(crt_stdio *st, uint64_t src,
                                size_t len) {
    if (st->fd <= 2) {
        if (st->fd == 0) {
            return -1; /* 入力専用 */
        }
        if (!compat_ptr_ok(src, len)) {
            return -1;
        }
        write_out((const char *)(uintptr_t)src, len);
        return (int64_t)len;
    }
    pe_file *f = pe_file_of(st->fd);
    if (f == NULL) {
        return -1;
    }
    return crt_file_write(f, src, len);
}



/* fopen モード文字列を解釈してストリームを開く。
 * 戻り値は _iob の添字、失敗は -1。 */
static int crt_open_stream(uint64_t name_ptr,
                           uint64_t mode_ptr) {
    char name[256];
    if (guest_copy_in_str(name_ptr, name, sizeof(name)) !=
        0) {
        crt_set_errno(22);
        return -1;
    }
    char mode[8];
    if (guest_copy_in_str(mode_ptr, mode, sizeof(mode)) !=
        0) {
        crt_set_errno(22);
        return -1;
    }
    int plus = 0;
    for (int i = 0; mode[i] != '\0'; i++) {
        if (mode[i] == '+') {
            plus = 1;
        }
    }
    int idx = -1;
    for (int i = 3; i < PE_CRT_IOB_COUNT; i++) {
        if (!g_crt_stdio[i].used) {
            idx = i;
            break;
        }
    }
    if (idx < 0) {
        crt_set_errno(24); /* EMFILE */
        return -1;
    }
    int err = 0;
    pe_file *f = NULL;
    if (mode[0] == 'r') {
        f = pe_vfs_open(name,
                        plus ? PE_OPEN_RW_EXIST
                             : PE_OPEN_READ,
                        &err);
    } else if (mode[0] == 'w') {
        f = pe_vfs_open(name,
                        plus ? PE_OPEN_RW_CREATE
                             : PE_OPEN_WRITE,
                        &err);
    } else if (mode[0] == 'a') {
        f = pe_vfs_open(name, PE_OPEN_APPEND, &err);
        if (f != NULL && plus) {
            /* a+ は読みもできる。バッファはそのままに、
             * 読み位置だけ先頭へ。 */
            f->write_mode = 2;
            f->off = 0;
        }
    }
    if (f == NULL) {
        crt_set_errno(err == 4 ? 24 : 2);
        return -1;
    }
    uint64_t h = pe_file_handle(f);
    crt_stdio *st = &g_crt_stdio[idx];
    st->used = 1;
    st->raw = 0;
    st->fd = h;
    st->eof = 0;
    st->err = 0;
    st->has_unget = 0;
    /* ゲスト側 FILE の _file 欄 (オフセット 28) も
     * 揃える。 */
    uint64_t fp = crt_file_va(idx);
    if (fp != 0) {
        *(int32_t *)(uintptr_t)(fp + 28) = (int32_t)h;
    }
    return idx;
}

static void crt_close_stream(int idx) {
    crt_stdio *st = &g_crt_stdio[idx];
    if (idx >= 3 && st->fd >= PE_HANDLE_BASE) {
        pe_file *f = pe_file_of(st->fd);
        if (f != NULL) {
            pe_vfs_close(f);
        }
    }
    st->used = 0;
    st->raw = 0;
    st->fd = 0;
    st->eof = 0;
    st->err = 0;
    st->has_unget = 0;
}

/* fd (コンソール 0/1/2 か pe_file ハンドル) から
 * crt_stdio を引く。raw の有無は問わない。 */
static crt_stdio *crt_stdio_by_fd(uint64_t fd) {
    for (int i = 0; i < PE_CRT_IOB_COUNT; i++) {
        if (g_crt_stdio[i].used && g_crt_stdio[i].fd == fd) {
            return &g_crt_stdio[i];
        }
    }
    return NULL;
}

/* ---- CRT: プロセス引数 ---- */

/* コマンドラインはスタブページ内に最大 2048 バイト。
 * 引数は最大 32 個、各 511 文字まで保持する。 */
#define PE_MAX_CMDLINE 2048
#define PE_MAX_ARGS 32
static char g_tok_text[PE_MAX_ARGS + 64][512];

static int crt_build_envp(void);

/* コマンドラインをトークン化し、argv / envp のゲスト
 * 配列をヒープに作る (初回だけ)。wild が非 0 なら
 * パターン展開も行う。 */
static int crt_build_args(int wild) {
    if (g_args_built) {
        return 0;
    }
    /* コマンドラインはランナーが自前のスタブページに
     * 置いた文字列で、検証範囲には入っていない。長さは
     * ランナー側でページ内に収まることが保証される
     * ため、そのまま読む (終端はページ内にある)。 */
    const char *cmd = "";
    static const char empty_cmd = '\0';
    if (g_pe_io.cmdline_va != 0) {
        cmd = (const char *)(uintptr_t)g_pe_io.cmdline_va;
    } else {
        cmd = &empty_cmd;
    }
    int ntok = 0;
    size_t i = 0;
    while (cmd[i] != '\0' && ntok < PE_MAX_ARGS + 64) {
        while (cmd[i] == ' ' || cmd[i] == '\t') {
            i++;
        }
        if (cmd[i] == '\0') {
            break;
        }
        int inq = 0;
        size_t o = 0;
        char *tok = g_tok_text[ntok];
        while (cmd[i] != '\0') {
            char c = cmd[i];
            if (c == '\\' && cmd[i + 1] == '"') {
                if (o < sizeof(g_tok_text[0]) - 1) {
                    tok[o++] = '"';
                }
                i += 2;
                continue;
            }
            if (c == '"') {
                inq = !inq;
                i++;
                continue;
            }
            if (!inq && (c == ' ' || c == '\t')) {
                break;
            }
            if (o < sizeof(g_tok_text[0]) - 1) {
                tok[o++] = c;
            }
            i++;
        }
        tok[o] = '\0';
        ntok++;
    }
    /* パターン展開 (該当ファイルがあれば置き換え)。 */
    if (wild) {
        static char exp_text[PE_MAX_ARGS + 64][512];
        int ne = 0;
        for (int t = 0; t < ntok && ne < PE_MAX_ARGS; t++) {
            const char *tok = g_tok_text[t];
            int has_pat = 0;
            for (int k = 0; tok[k] != '\0'; k++) {
                if (tok[k] == '*' || tok[k] == '?') {
                    has_pat = 1;
                }
            }
            int matched = 0;
            if (has_pat) {
                size_t count = vfs_file_count();
                for (size_t fi = 0;
                     fi < count && ne < PE_MAX_ARGS; fi++) {
                    const char *fn = vfs_file_name(fi);
                    if (fn != NULL &&
                        find_pattern_match(tok, fn)) {
                        size_t L = strlen(fn);
                        if (L >= sizeof(exp_text[0])) {
                            L = sizeof(exp_text[0]) - 1;
                        }
                        memcpy(exp_text[ne], fn, L);
                        exp_text[ne][L] = '\0';
                        ne++;
                        matched = 1;
                    }
                }
            }
            if (!matched) {
                size_t L = strlen(tok);
                if (L >= sizeof(exp_text[0])) {
                    L = sizeof(exp_text[0]) - 1;
                }
                memcpy(exp_text[ne], tok, L);
                exp_text[ne][L] = '\0';
                ne++;
            }
        }
        memcpy(g_tok_text, exp_text, sizeof(g_tok_text));
        ntok = ne;
    }
    if (ntok > PE_MAX_ARGS) {
        ntok = PE_MAX_ARGS;
    }
    uint64_t argv = heap_alloc((size_t)(ntok + 1) * 8);
    if (argv == 0) {
        return -1;
    }
    for (int t = 0; t < ntok; t++) {
        size_t L = strlen(g_tok_text[t]);
        uint64_t s = heap_alloc(L + 1);
        if (s == 0) {
            return -1;
        }
        memcpy((void *)(uintptr_t)s, g_tok_text[t], L + 1);
        ((uint64_t *)(uintptr_t)argv)[t] = s;
    }
    ((uint64_t *)(uintptr_t)argv)[ntok] = 0;
    if (crt_build_envp() != 0) {
        return -1;
    }
    g_argc = ntok;
    g_argv_va = argv;
    /* UCRT の __argc / __argv 実体へも反映する
     * (実物では CRT ライブラリ側の初期化が埋める
     * 値で、__getmainargs の経路でも同じ実体が見える
     * ように揃える)。 */
    uint64_t cd = crtdata_va();
    if (cd != 0) {
        *(int32_t *)(uintptr_t)(cd + PE_CRT_OFF_ARGC) = ntok;
        *(uint64_t *)(uintptr_t)(cd + PE_CRT_OFF_ARGVP) = argv;
    }
    g_args_built = 1;
    return 0;
}

/* ワイド版の引数配列 (UTF-16) を作る (初回だけ)。
 * ナロー版の解析結果を変換し、__wargv 実体へ向ける。
 * 変換は CP932 経由 (この層の多バイト側の統一)。 */
static int crt_build_wargv(void) {
    if (g_wargv_va != 0) {
        return 0;
    }
    if (!g_args_built) {
        return -1;
    }
    uint64_t wargv = heap_alloc((size_t)(g_argc + 1) * 8);
    if (wargv == 0) {
        return -1;
    }
    for (int t = 0; t < g_argc; t++) {
        const char *s = (const char *)(uintptr_t)(
            ((const uint64_t *)(uintptr_t)g_argv_va)[t]);
        size_t bl = strlen(s);
        uint16_t wbuf[512];
        size_t wn = 0, si = 0;
        while (si <= bl && wn < sizeof(wbuf) / 2 - 1) {
            size_t used = 0;
            uint32_t ch = crt_mb_next(932,
                                      (const uint8_t *)s + si,
                                      bl + 1 - si, &used);
            if (used == 0) {
                break;
            }
            si += used;
            wn += utf16_encode(ch, wbuf + wn);
        }
        wbuf[wn] = 0;
        uint64_t ws = heap_alloc((wn + 1) * 2);
        if (ws == 0) {
            return -1;
        }
        memcpy((void *)(uintptr_t)ws, wbuf, (wn + 1) * 2);
        ((uint64_t *)(uintptr_t)wargv)[t] = ws;
    }
    ((uint64_t *)(uintptr_t)wargv)[g_argc] = 0;
    g_wargv_va = wargv;
    uint64_t cd = crtdata_va();
    if (cd != 0) {
        *(uint64_t *)(uintptr_t)(cd + PE_CRT_OFF_WARGVP) =
            wargv;
    }
    return 0;
}

/* 環境: "名前=値" の配列を作る (初回だけ)。
 * _environ / __initenv も同じ配列へ向ける。 */
static int crt_build_envp(void) {
    if (g_envp_va != 0) {
        return 0;
    }
    int nenv = 0;
    for (int e = 0; e < PE_MAX_ENV; e++) {
        if (g_pe_env[e].used) {
            nenv++;
        }
    }
    uint64_t envp = heap_alloc((size_t)(nenv + 1) * 8);
    if (envp == 0) {
        return -1;
    }
    int ei = 0;
    for (int e = 0; e < PE_MAX_ENV; e++) {
        if (!g_pe_env[e].used) {
            continue;
        }
        char buf[32 + 64 + 2];
        size_t a = strlen(g_pe_env[e].name);
        size_t b = strlen(g_pe_env[e].value);
        memcpy(buf, g_pe_env[e].name, a);
        buf[a] = '=';
        memcpy(buf + a + 1, g_pe_env[e].value, b + 1);
        uint64_t s = heap_alloc(a + 1 + b + 1);
        if (s == 0) {
            return -1;
        }
        memcpy((void *)(uintptr_t)s, buf, a + 1 + b + 1);
        ((uint64_t *)(uintptr_t)envp)[ei++] = s;
    }
    ((uint64_t *)(uintptr_t)envp)[ei] = 0;
    g_envp_va = envp;
    uint64_t cd = crtdata_va();
    if (cd != 0) {
        *(uint64_t *)(uintptr_t)(cd + PE_CRT_OFF_ENVIRON) =
            envp;
        *(uint64_t *)(uintptr_t)(cd + PE_CRT_OFF_INITENV) =
            envp;
    }
    return 0;
}

/* ワイド版の環境配列 (UTF-16) を作る (初回だけ)。
 * _wenviron へ向ける。変換は CP932 経由 (この層の
 * 多バイト側の統一)。 */
static int crt_build_wenvp(void) {
    if (g_wenvp_va != 0) {
        return 0;
    }
    int nenv = 0;
    for (int e = 0; e < PE_MAX_ENV; e++) {
        if (g_pe_env[e].used) {
            nenv++;
        }
    }
    uint64_t wenvp = heap_alloc((size_t)(nenv + 1) * 8);
    if (wenvp == 0) {
        return -1;
    }
    int ei = 0;
    for (int e = 0; e < PE_MAX_ENV; e++) {
        if (!g_pe_env[e].used) {
            continue;
        }
        char buf[32 + 64 + 2];
        size_t a = strlen(g_pe_env[e].name);
        size_t b = strlen(g_pe_env[e].value);
        memcpy(buf, g_pe_env[e].name, a);
        buf[a] = '=';
        memcpy(buf + a + 1, g_pe_env[e].value, b + 1);
        size_t bl = a + 1 + b;
        uint16_t wbuf[32 + 64 + 2];
        size_t wn = 0, si = 0;
        while (si <= bl && wn < sizeof(wbuf) / 2) {
            size_t used = 0;
            uint32_t ch = crt_mb_next(932,
                                      (const uint8_t *)buf +
                                          si,
                                      bl + 1 - si, &used);
            if (used == 0) {
                break;
            }
            si += used;
            wn += utf16_encode(ch, wbuf + wn);
        }
        uint64_t s = heap_alloc(wn * 2);
        if (s == 0) {
            return -1;
        }
        memcpy((void *)(uintptr_t)s, wbuf, wn * 2);
        ((uint64_t *)(uintptr_t)wenvp)[ei++] = s;
    }
    ((uint64_t *)(uintptr_t)wenvp)[ei] = 0;
    g_wenvp_va = wenvp;
    uint64_t cd = crtdata_va();
    if (cd != 0) {
        *(uint64_t *)(uintptr_t)(cd + PE_CRT_OFF_WENVIRON) =
            wenvp;
    }
    return 0;
}

/* ---- CRT: 時刻 ---- */

static void unix_to_tm(uint64_t unix, int32_t *tm) {
    uint16_t st[8];
    unix_to_systemtime(unix, st);
    tm[0] = st[6];
    tm[1] = st[5];
    tm[2] = st[4];
    tm[3] = st[3];
    tm[4] = st[1] - 1;
    tm[5] = st[0] - 1900;
    tm[6] = st[2];
    static const int mdays[12] = {31, 28, 31, 30, 31, 30,
                                  31, 31, 30, 31, 30, 31};
    int leap = (st[0] % 4 == 0 &&
                (st[0] % 100 != 0 || st[0] % 400 == 0));
    int yday = st[3] - 1;
    for (int m = 0; m + 1 < st[1]; m++) {
        yday += mdays[m];
    }
    if (st[1] > 2 && leap) {
        yday++;
    }
    tm[7] = yday;
    tm[8] = 0;
}

static int64_t days_from_civil(int64_t y, int64_t m,
                               int64_t d) {
    y -= (m <= 2);
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 +
                  d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

/* ---- CRT: 変換ヘルパー ---- */

/* ワイド文字列をゲストバッファへ書く (KERNEL32 の W 版
 * 用)。戻り値は必要な文字数 (NUL 含む)。 */
static int64_t crt_write_wstr(uint64_t dst, uint32_t cap,
                              const char *mb) {
    uint16_t tmp[256];
    size_t mlen = strlen(mb);
    size_t n = 0;
    size_t off = 0;
    while (off < mlen && n < 255) {
        size_t u = 0;
        uint32_t cp = crt_mb_next(932, (const uint8_t *)mb + off,
                                  mlen - off, &u);
        if (u == 0) {
            break;
        }
        off += u;
        n += utf16_encode(cp, tmp + n);
    }
    tmp[n] = 0;
    size_t need = n + 1;
    if (dst == 0) {
        return (int64_t)need;
    }
    if (cap < need || !compat_ptr_ok(dst, need * 2)) {
        g_last_error = 122;
        return 0;
    }
    memcpy((void *)(uintptr_t)dst, tmp, need * 2);
    return (int64_t)need;
}

/* ゲストのワイド文字列を多バイト (CP932) で読む。 */
static int crt_read_wstr(uint64_t src, char *out,
                         size_t cap) {
    if (src == 0 || !compat_ptr_ok(src, 2)) {
        return -1;
    }
    const uint16_t *w = (const uint16_t *)(uintptr_t)src;
    size_t o = 0;
    for (int i = 0; i < 4096; i++) {
        if (!compat_ptr_ok(src + (uint64_t)i * 2, 2)) {
            return -1;
        }
        size_t used = 0;
        uint32_t cp = utf16_next(w + i, 4096 - i, &used);
        if (used == 0) {
            return -1;
        }
        i += (int)used - 1;
        if (cp == 0) {
            break;
        }
        int rep = 0;
        uint8_t enc[4];
        size_t en = crt_mb_encode(cp, 932, enc, &rep);
        if (o + en >= cap) {
            return -1;
        }
        memcpy(out + o, enc, en);
        o += en;
    }
    out[o] = '\0';
    return 0;
}

/* WideCharToMultiByte の実体。変換は 1 回あたり入力
 * 16383 バイト / 出力も同程度まで (それ以上は失敗)。 */
static int64_t crt_wide_to_mb(uint32_t cp, uint64_t wsrc,
                              int32_t wlen, uint64_t dst,
                              int32_t dcap) {
    if (!crt_cp_supported(cp)) {
        g_last_error = 87;
        return 0;
    }
    if (cp == 0) {
        cp = 932;
    }
    static uint16_t wbuf[8192];
    size_t wn;
    if (wlen < 0) {
        wn = 0;
        while (wn < 8191) {
            if (!compat_ptr_ok(wsrc + wn * 2, 2)) {
                g_last_error = 998;
                return 0;
            }
            uint16_t c = *(const uint16_t *)(uintptr_t)(
                wsrc + wn * 2);
            wn++;
            if (c == 0) {
                break;
            }
        }
    } else {
        wn = (size_t)wlen;
        if (wn > 8191 ||
            !compat_ptr_ok(wsrc, wn * 2)) {
            g_last_error = 998;
            return 0;
        }
    }
    memcpy(wbuf, (const void *)(uintptr_t)wsrc, wn * 2);
    static uint8_t obuf[16384];
    size_t on = 0;
    size_t wi = 0;
    g_w2mb_used_default = 0;
    while (wi < wn) {
        size_t used = 0;
        uint32_t ch = utf16_next(wbuf + wi, wn - wi, &used);
        if (used == 0) {
            break;
        }
        wi += used;
        int rep = 0;
        if (on + 4 >= sizeof(obuf)) {
            g_last_error = 122;
            return 0;
        }
        on += crt_mb_encode(ch, cp, obuf + on, &rep);
        if (rep) {
            g_w2mb_used_default = 1;
        }
        if (ch == 0 && wlen < 0) {
            break; /* NUL は数えて終わる */
        }
    }
    if (dst == 0 || dcap == 0) {
        return (int64_t)on;
    }
    if ((size_t)dcap < on || !compat_ptr_ok(dst, on)) {
        g_last_error = 122;
        return 0;
    }
    memcpy((void *)(uintptr_t)dst, obuf, on);
    return (int64_t)on;
}

static int64_t crt_mb_to_wide(uint32_t cp, uint64_t src,
                              int32_t slen, uint64_t dst,
                              int32_t wcap) {
    if (!crt_cp_supported(cp)) {
        g_last_error = 87;
        return 0;
    }
    if (cp == 0) {
        cp = 932;
    }
    static uint8_t sbuf[16384];
    size_t sn;
    if (slen < 0) {
        sn = guest_strlen(src, 16383);
        if (sn >= 16383) {
            g_last_error = 998;
            return 0;
        }
        sn += 1; /* NUL も数える */
    } else {
        sn = (size_t)slen;
        if (sn > 16383 || !compat_ptr_ok(src, sn)) {
            g_last_error = 998;
            return 0;
        }
    }
    memcpy(sbuf, (const void *)(uintptr_t)src, sn);
    static uint16_t obuf[8192];
    size_t on = 0;
    size_t si = 0;
    while (si < sn) {
        size_t used = 0;
        uint32_t ch = crt_mb_next(cp, sbuf + si, sn - si,
                                  &used);
        if (used == 0) {
            break;
        }
        si += used;
        if (on + 2 >= 8192) {
            g_last_error = 122;
            return 0;
        }
        on += utf16_encode(ch, obuf + on);
        if (ch == 0 && slen < 0) {
            break;
        }
    }
    if (dst == 0 || wcap == 0) {
        return (int64_t)on;
    }
    if ((size_t)wcap < on || !compat_ptr_ok(dst, on * 2)) {
        g_last_error = 122;
        return 0;
    }
    memcpy((void *)(uintptr_t)dst, obuf, on * 2);
    return (int64_t)on;
}

/* ---- printf の出力先 ----
 * 書式化の結果は一度ホスト側バッファ (64 KB) に集めて
 * から届ける。ゲストバッファへの書き込みは長さを確定
 * してから検証つきで行えるし、ストリームへの書き込み
 * もホストポインタ版で一括できる。1 回の printf 系
 * 呼び出しの出力上限は 64 KB。 */
static char g_fmt_out[65536];

typedef struct {
    size_t len; /* 書けたはずの総文字数 */
    int overflow;
} host_sink_ctx;

static void host_emit(void *vctx, const char *data,
                      size_t n) {
    host_sink_ctx *c = (host_sink_ctx *)vctx;
    for (size_t i = 0; i < n; i++) {
        if (c->len < sizeof(g_fmt_out)) {
            g_fmt_out[c->len] = data[i];
        } else {
            c->overflow = 1;
        }
        c->len++;
    }
}

/* 書式化して g_fmt_out に集める。戻り値は総文字数、
 * 失敗は -1。 */
static int crt_format(uint64_t fmt_ptr, gva *va) {
    host_sink_ctx hc;
    hc.len = 0;
    hc.overflow = 0;
    fmt_sink sink;
    sink.ctx = &hc;
    sink.emit = host_emit;
    sink.total = 0;
    sink.error = 0;
    int total = fmt_vformat(&sink, fmt_ptr, va);
    if (total < 0) {
        return -1;
    }
    return total;
}

/* 集めた出力をストリームへ届ける。 */
static int crt_deliver_stream(crt_stdio *st, size_t len) {
    if (st->fd <= 2) {
        if (st->fd == 0) {
            return -1;
        }
        write_out(g_fmt_out, len);
        return 0;
    }
    pe_file *f = pe_file_of(st->fd);
    if (f == NULL) {
        return -1;
    }
    return (crt_file_write_host(f,
                                 (const uint8_t *)g_fmt_out,
                                 len) < 0)
               ? -1
               : 0;
}

/* ワイド書式 (UTF-16) をナロー書式 + 変換済み引数
 * 並びへ直して crt_format へ渡す (段階 C3 の
 * __stdio_common_vfwprintf 用)。意味論は UCRT の
 * ワイド printf に合わせる: %s はワイド文字列、%S は
 * ナロー文字列、%c はワイド文字として引数を取り、
 * 出力は CP932 のバイト列にする。未対応の指定子や
 * 変換不能は -1 (可視に失敗)。 */
static int crt_format_wide(uint64_t wfmt_ptr, uint64_t ap_base) {
    if (!compat_ptr_ok(wfmt_ptr, 2)) {
        return -1;
    }
    const uint16_t *wf = (const uint16_t *)(uintptr_t)wfmt_ptr;
    size_t wlen = 0;
    while (wlen < 4096 &&
           compat_ptr_ok(wfmt_ptr + wlen * 2, 2) &&
           wf[wlen] != 0) {
        wlen++;
    }
    if (wlen >= 4096) {
        return -1;
    }
    char *nfmt = (char *)(uintptr_t)heap_alloc(16384);
    uint64_t *nargs =
        (uint64_t *)(uintptr_t)heap_alloc(32 * 8);
    if (nfmt == 0 || nargs == 0) {
        return -1;
    }
    gva_mem_ctx src;
    src.base = ap_base;
    src.n = 0;
    size_t fi = 0, o = 0;
    int ai = 0;
    while (fi < wlen) {
        if (wf[fi] != '%') {
            size_t used = 0;
            uint32_t cp = utf16_next(wf + fi, wlen - fi,
                                     &used);
            if (used == 0 || o + 4 >= 16384) {
                return -1;
            }
            fi += used;
            int rep = 0;
            o += crt_mb_encode(cp, 932, (uint8_t *)nfmt + o,
                               &rep);
            continue;
        }
        fi++;
        if (fi < wlen && wf[fi] == '%') {
            if (o + 2 >= 16384) {
                return -1;
            }
            nfmt[o++] = '%';
            nfmt[o++] = '%';
            fi++;
            continue;
        }
        /* 指定子を分解する。 */
        size_t spec = o;
        nfmt[o++] = '%';
        while (fi < wlen &&
               (wf[fi] == '-' || wf[fi] == '+' ||
                wf[fi] == ' ' || wf[fi] == '0' ||
                wf[fi] == '#')) {
            if (o + 1 >= 16384) {
                return -1;
            }
            nfmt[o++] = (char)wf[fi++];
        }
        int star_w = 0;
        if (fi < wlen && wf[fi] == '*') {
            star_w = 1;
            nfmt[o++] = '*';
            fi++;
        } else {
            while (fi < wlen && wf[fi] >= '0' &&
                   wf[fi] <= '9') {
                if (o + 1 >= 16384) {
                    return -1;
                }
                nfmt[o++] = (char)wf[fi++];
            }
        }
        int star_p = 0, has_prec = 0;
        if (fi < wlen && wf[fi] == '.') {
            has_prec = 1;
            nfmt[o++] = '.';
            fi++;
            if (fi < wlen && wf[fi] == '*') {
                star_p = 1;
                nfmt[o++] = '*';
                fi++;
            } else {
                while (fi < wlen && wf[fi] >= '0' &&
                       wf[fi] <= '9') {
                    if (o + 1 >= 16384) {
                        return -1;
                    }
                    nfmt[o++] = (char)wf[fi++];
                }
            }
        }
        (void)has_prec;
        /* 長さ修飾: 0 なし、1 h、2 hh、3 l、4 ll、
         * 5 その他 (w / L / j / z / t)。 */
        int lenmod = 0;
        size_t lenmod_at = o;
        if (fi < wlen && wf[fi] == 'h') {
            fi++;
            if (fi < wlen && wf[fi] == 'h') {
                lenmod = 2;
                fi++;
            } else {
                lenmod = 1;
            }
            nfmt[o++] = 'h';
            if (lenmod == 2) {
                nfmt[o++] = 'h';
            }
        } else if (fi < wlen && wf[fi] == 'l') {
            fi++;
            if (fi < wlen && wf[fi] == 'l') {
                lenmod = 4;
                fi++;
                nfmt[o++] = 'l';
                nfmt[o++] = 'l';
            } else {
                lenmod = 3;
                nfmt[o++] = 'l';
            }
        } else if (fi < wlen &&
                   (wf[fi] == 'w' || wf[fi] == 'L' ||
                    wf[fi] == 'j' || wf[fi] == 'z' ||
                    wf[fi] == 't')) {
            lenmod = 5;
            nfmt[o++] = (char)wf[fi++];
        }
        if (fi >= wlen || ai + 3 > 32) {
            return -1;
        }
        char conv = (wf[fi] < 128) ? (char)wf[fi] : '\0';
        fi++;
        if (star_w) {
            nargs[ai++] = gva_mem_next(&src);
        }
        if (star_p) {
            nargs[ai++] = gva_mem_next(&src);
        }
        if (conv == 's' || conv == 'S') {
            /* ワイド文字列かナロー文字列か。 */
            int wide;
            if (conv == 's') {
                wide = (lenmod != 1 && lenmod != 2);
            } else {
                wide = (lenmod == 3 || lenmod == 4 ||
                        lenmod == 5);
            }
            uint64_t arg = gva_mem_next(&src);
            if (!wide) {
                nargs[ai++] = arg;
                o = lenmod_at; /* 修飾を落として %s に */
                nfmt[o++] = 's';
                (void)spec;
            } else {
                if (arg == 0) {
                    nargs[ai++] = 0;
                    o = lenmod_at;
                    nfmt[o++] = 's';
                } else {
                    /* ワイド文字列を CP932 へ変換した
                     * コピーをヒープに作る。 */
                    if (!compat_ptr_ok(arg, 2)) {
                        return -1;
                    }
                    const uint16_t *ws =
                        (const uint16_t *)(uintptr_t)arg;
                    size_t wl = 0;
                    while (wl < 4096 &&
                           compat_ptr_ok(arg + wl * 2, 2) &&
                           ws[wl] != 0) {
                        wl++;
                    }
                    if (wl >= 4096) {
                        return -1;
                    }
                    char *copy =
                        (char *)(uintptr_t)heap_alloc(8192);
                    if (copy == 0) {
                        return -1;
                    }
                    size_t co = 0, wi = 0;
                    while (wi < wl) {
                        size_t used = 0;
                        uint32_t cp =
                            utf16_next(ws + wi, wl - wi,
                                       &used);
                        if (used == 0 || co + 4 >= 8192) {
                            return -1;
                        }
                        wi += used;
                        int rep = 0;
                        co += crt_mb_encode(
                            cp, 932, (uint8_t *)copy + co,
                            &rep);
                    }
                    copy[co] = '\0';
                    nargs[ai++] =
                        (uint64_t)(uintptr_t)copy;
                    o = lenmod_at;
                    nfmt[o++] = 's';
                }
            }
            continue;
        }
        if (conv == 'c' || conv == 'C') {
            uint64_t arg = gva_mem_next(&src);
            int wide = (conv == 'C') ||
                       (lenmod != 1 && lenmod != 2);
            if (!wide) {
                nargs[ai++] = arg;
                o = lenmod_at;
                nfmt[o++] = 'c';
            } else {
                /* ワイド文字 1 つを CP932 の 1 文字へ。
                 * 2 バイト文字はこの層の %c では表せ
                 * ないため '?' になる (実物でもバイト
                 * 指向ストリームでは欠落する)。 */
                uint16_t one[2];
                one[0] = (uint16_t)arg;
                one[1] = 0;
                size_t used = 0;
                uint32_t cp = utf16_next(one, 1, &used);
                uint8_t enc[4];
                int rep = 0;
                size_t en = crt_mb_encode(cp, 932, enc,
                                          &rep);
                nargs[ai++] = (en == 1) ? enc[0] : '?';
                o = lenmod_at;
                nfmt[o++] = 'c';
            }
            continue;
        }
        if (conv == 'd' || conv == 'i' || conv == 'u' ||
            conv == 'x' || conv == 'X' || conv == 'o' ||
            conv == 'f' || conv == 'F' || conv == 'e' ||
            conv == 'E' || conv == 'g' || conv == 'G' ||
            conv == 'a' || conv == 'A' || conv == 'p' ||
            conv == 'n') {
            nargs[ai++] = gva_mem_next(&src);
            if (o + 1 >= 16384) {
                return -1;
            }
            nfmt[o++] = conv;
            continue;
        }
        return -1; /* 未対応の変換は可視に失敗 */
    }
    if (o + 1 >= 16384) {
        return -1;
    }
    nfmt[o] = '\0';
    gva va;
    gva_mem_ctx mc;
    mc.base = (uint64_t)(uintptr_t)nargs;
    mc.n = 0;
    va.next = gva_mem_next;
    va.ctx = &mc;
    return crt_format((uint64_t)(uintptr_t)nfmt, &va);
}

/* strtol 系の共通パース。戻り値は符号つきの値 (64
 * ビット)。*used は消費文字数 (数字が無ければ 0)。 */
static uint64_t crt_strto(const char *s, int base,
                          size_t *used) {
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' ||
           s[i] == '\v' || s[i] == '\f' || s[i] == '\r') {
        i++;
    }
    int neg = 0;
    if (s[i] == '+') {
        i++;
    } else if (s[i] == '-') {
        neg = 1;
        i++;
    }
    if ((base == 0 || base == 16) && s[i] == '0' &&
        (s[i + 1] == 'x' || s[i + 1] == 'X')) {
        i += 2;
        base = 16;
    }
    if (base == 0) {
        base = (s[i] == '0') ? 8 : 10;
    }
    uint64_t v = 0;
    int any = 0;
    for (;;) {
        char c = s[i];
        int d;
        if (c >= '0' && c <= '9') {
            d = c - '0';
        } else if (c >= 'a' && c <= 'z') {
            d = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'Z') {
            d = c - 'A' + 10;
        } else {
            break;
        }
        if (d >= base) {
            break;
        }
        v = v * (uint64_t)base + (uint64_t)d;
        i++;
        any = 1;
    }
    *used = any ? i : 0;
    return neg ? (uint64_t)(-(int64_t)v) : v;
}

/* 10 進整形 (strftime 用)。width まで pad で埋める。 */
static void crt_dec(char *out, int v, int width, char pad) {
    char rev[16];
    int n = 0;
    int neg = 0;
    if (v < 0) {
        neg = 1;
        v = -v;
    }
    do {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    } while (v != 0 && n < 15);
    int o = 0;
    if (neg) {
        out[o++] = '-';
    }
    while (o + n < width) {
        out[o++] = pad;
    }
    while (n > 0) {
        out[o++] = rev[--n];
    }
    out[o] = '\0';
}

/* ================================================================
 * CRT (msvcrt) と段階 C2 の KERNEL32 補完の振り分け。
 * 名前が一致したら 1 を返して *out に戻り値を入れる。
 * ================================================================ */
static int crt_dispatch(const char *fn, compat_regs *r,
                        int64_t *out) {
    /* ---- メモリ ---- */
    if (strcmp(fn, "malloc") == 0) {
        uint64_t n = r->rcx;
        *out = (int64_t)heap_alloc(n != 0 ? n : 1);
        return 1;
    }
    if (strcmp(fn, "calloc") == 0) {
        uint64_t cnt = r->rcx, sz = r->rdx;
        if (sz != 0 && cnt > (1ULL << 32) / sz) {
            *out = 0;
            return 1;
        }
        uint64_t n = cnt * sz;
        uint64_t p = heap_alloc(n != 0 ? n : 1);
        if (p != 0) {
            memset((void *)(uintptr_t)p, 0, (size_t)n);
        }
        *out = (int64_t)p;
        return 1;
    }
    if (strcmp(fn, "realloc") == 0) {
        if (r->rcx == 0) {
            *out = (int64_t)heap_alloc(r->rdx != 0 ? r->rdx
                                                   : 1);
            return 1;
        }
        if (r->rdx == 0) {
            heap_free(r->rcx);
            *out = 0;
            return 1;
        }
        *out = (int64_t)heap_realloc(r->rcx, r->rdx);
        return 1;
    }
    if (strcmp(fn, "free") == 0) {
        if (r->rcx != 0) {
            heap_free(r->rcx);
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_msize") == 0) {
        *out = (r->rcx != 0) ? (int64_t)heap_size_of(r->rcx)
                             : -1;
        return 1;
    }
    if (strcmp(fn, "memcpy") == 0 || strcmp(fn, "memmove") == 0) {
        if (!compat_ptr_ok(r->rcx, (size_t)r->r8) ||
            !compat_ptr_ok(r->rdx, (size_t)r->r8)) {
            *out = 0;
            return 1;
        }
        memmove((void *)(uintptr_t)r->rcx,
                (const void *)(uintptr_t)r->rdx,
                (size_t)r->r8);
        *out = (int64_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "memset") == 0) {
        if (!compat_ptr_ok(r->rcx, (size_t)r->r8)) {
            *out = 0;
            return 1;
        }
        memset((void *)(uintptr_t)r->rcx, (int)r->rdx,
               (size_t)r->r8);
        *out = (int64_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "memcmp") == 0) {
        if (!compat_ptr_ok(r->rcx, (size_t)r->r8) ||
            !compat_ptr_ok(r->rdx, (size_t)r->r8)) {
            *out = 0;
            return 1;
        }
        *out = memcmp((const void *)(uintptr_t)r->rcx,
                      (const void *)(uintptr_t)r->rdx,
                      (size_t)r->r8);
        return 1;
    }
    if (strcmp(fn, "memchr") == 0) {
        if (!compat_ptr_ok(r->rcx, (size_t)r->r8)) {
            *out = 0;
            return 1;
        }
        const uint8_t *p =
            (const uint8_t *)(uintptr_t)r->rcx;
        *out = 0;
        for (size_t i = 0; i < (size_t)r->r8; i++) {
            if (p[i] == (uint8_t)r->rdx) {
                *out = (int64_t)(r->rcx + i);
                break;
            }
        }
        return 1;
    }
    /* ---- 文字列 ---- */
    if (strcmp(fn, "strlen") == 0) {
        *out = (int64_t)guest_strlen(r->rcx, 1048576);
        return 1;
    }
    if (strcmp(fn, "strnlen") == 0) {
        size_t n = guest_strlen(r->rcx, (size_t)r->rdx);
        *out = (int64_t)((n > (size_t)r->rdx)
                              ? (size_t)r->rdx
                              : n);
        return 1;
    }
    if (strcmp(fn, "strcpy") == 0 || strcmp(fn, "strcat") == 0) {
        int is_cat = (fn[3] == 'c' && fn[4] == 'a');
        size_t sl = guest_strlen(r->rdx, 1048576);
        size_t dl = is_cat ? guest_strlen(r->rcx, 1048576)
                           : 0;
        if (sl >= 1048576 ||
            !compat_ptr_ok(r->rcx, dl + sl + 1)) {
            *out = 0;
            return 1;
        }
        memcpy((char *)(uintptr_t)r->rcx + dl,
               (const char *)(uintptr_t)r->rdx, sl + 1);
        *out = (int64_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "strncpy") == 0 ||
        strcmp(fn, "strncat") == 0) {
        int is_cat = (fn[5] == 'a');
        size_t n = (size_t)r->r8;
        size_t sl = guest_strlen(r->rdx, n + 1);
        if (sl > n) {
            sl = n;
        }
        size_t dl = is_cat ? guest_strlen(r->rcx, 1048576)
                           : 0;
        if (!compat_ptr_ok(r->rcx, dl + n)) {
            *out = 0;
            return 1;
        }
        char *d = (char *)(uintptr_t)r->rcx + dl;
        memcpy(d, (const char *)(uintptr_t)r->rdx, sl);
        if (is_cat) {
            d[sl] = '\0';
        } else if (sl < n) {
            memset(d + sl, 0, n - sl);
        }
        *out = (int64_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "strcmp") == 0 || strcmp(fn, "strncmp") == 0) {
        size_t cap = (fn[4] == 'n') ? (size_t)r->r8 : 1048576;
        const uint8_t *a =
            (const uint8_t *)(uintptr_t)r->rcx;
        const uint8_t *b =
            (const uint8_t *)(uintptr_t)r->rdx;
        if (!compat_ptr_ok(r->rcx, 1) ||
            !compat_ptr_ok(r->rdx, 1)) {
            *out = 0;
            return 1;
        }
        size_t i = 0;
        int res = 0;
        while (i < cap) {
            if (!compat_ptr_ok(r->rcx + i, 1) ||
                !compat_ptr_ok(r->rdx + i, 1)) {
                break;
            }
            if (a[i] != b[i] || a[i] == 0) {
                res = (int)a[i] - (int)b[i];
                break;
            }
            i++;
        }
        *out = res;
        return 1;
    }
    if (strcmp(fn, "strdup") == 0 || strcmp(fn, "_strdup") == 0) {
        size_t l = guest_strlen(r->rcx, 1048576);
        if (l >= 1048576) {
            *out = 0;
            return 1;
        }
        uint64_t p = heap_alloc(l + 1);
        if (p != 0) {
            memcpy((void *)(uintptr_t)p,
                   (const void *)(uintptr_t)r->rcx, l + 1);
        }
        *out = (int64_t)p;
        return 1;
    }
    if (strcmp(fn, "strchr") == 0 || strcmp(fn, "strrchr") == 0) {
        int rev = (fn[3] == 'r');
        size_t l = guest_strlen(r->rcx, 1048576);
        const char *s = (const char *)(uintptr_t)r->rcx;
        *out = 0;
        if (!rev) {
            for (size_t i = 0; i <= l; i++) {
                if (s[i] == (char)r->rdx) {
                    *out = (int64_t)(r->rcx + i);
                    break;
                }
                if (s[i] == '\0') {
                    break;
                }
            }
        } else {
            for (size_t i = l + 1; i-- > 0;) {
                if (s[i] == (char)r->rdx) {
                    *out = (int64_t)(r->rcx + i);
                    break;
                }
            }
        }
        return 1;
    }
    if (strcmp(fn, "strstr") == 0) {
        size_t hl = guest_strlen(r->rcx, 1048576);
        size_t nl = guest_strlen(r->rdx, 1048576);
        const char *h = (const char *)(uintptr_t)r->rcx;
        const char *nd = (const char *)(uintptr_t)r->rdx;
        *out = 0;
        if (nl == 0) {
            *out = (int64_t)r->rcx;
            return 1;
        }
        for (size_t i = 0; i + nl <= hl; i++) {
            if (memcmp(h + i, nd, nl) == 0) {
                *out = (int64_t)(r->rcx + i);
                break;
            }
        }
        return 1;
    }
    if (strcmp(fn, "strspn") == 0 || strcmp(fn, "strcspn") == 0) {
        int comp = (fn[3] == 'c');
        const char *s = (const char *)(uintptr_t)r->rcx;
        const char *set = (const char *)(uintptr_t)r->rdx;
        size_t sl = guest_strlen(r->rcx, 1048576);
        size_t setl = guest_strlen(r->rdx, 1048576);
        size_t i = 0;
        for (; i < sl; i++) {
            int in = 0;
            for (size_t j = 0; j < setl; j++) {
                if (s[i] == set[j]) {
                    in = 1;
                    break;
                }
            }
            if (in == comp) {
                break;
            }
        }
        *out = (int64_t)i;
        return 1;
    }
    if (strcmp(fn, "strpbrk") == 0) {
        const char *s = (const char *)(uintptr_t)r->rcx;
        const char *set = (const char *)(uintptr_t)r->rdx;
        size_t sl = guest_strlen(r->rcx, 1048576);
        size_t setl = guest_strlen(r->rdx, 1048576);
        *out = 0;
        for (size_t i = 0; i < sl; i++) {
            for (size_t j = 0; j < setl; j++) {
                if (s[i] == set[j]) {
                    *out = (int64_t)(r->rcx + i);
                    i = sl;
                    break;
                }
            }
        }
        return 1;
    }
    if (strcmp(fn, "strtok") == 0) {
        const char *delim = (const char *)(uintptr_t)r->rdx;
        if (r->rdx == 0 ||
            !compat_ptr_ok(r->rdx, 1)) {
            *out = 0;
            return 1;
        }
        uint64_t cur = (r->rcx != 0) ? r->rcx : g_strtok_save;
        if (cur == 0 || !compat_ptr_ok(cur, 1)) {
            *out = 0;
            return 1;
        }
        char *s = (char *)(uintptr_t)cur;
        size_t dl = guest_strlen(r->rdx, 256);
        /* 区切りを飛ばす */
        size_t i = 0;
        for (;;) {
            if (!compat_ptr_ok(cur + i, 1)) {
                *out = 0;
                g_strtok_save = 0;
                return 1;
            }
            if (s[i] == '\0') {
                *out = 0;
                g_strtok_save = 0;
                return 1;
            }
            int isd = 0;
            for (size_t j = 0; j < dl; j++) {
                if (s[i] == delim[j]) {
                    isd = 1;
                }
            }
            if (!isd) {
                break;
            }
            i++;
        }
        size_t start = i;
        for (;;) {
            if (!compat_ptr_ok(cur + i, 1)) {
                break;
            }
            if (s[i] == '\0') {
                g_strtok_save = cur + i;
                break;
            }
            int isd = 0;
            for (size_t j = 0; j < dl; j++) {
                if (s[i] == delim[j]) {
                    isd = 1;
                }
            }
            if (isd) {
                s[i] = '\0';
                g_strtok_save = cur + i + 1;
                break;
            }
            i++;
        }
        *out = (int64_t)(cur + start);
        return 1;
    }
    if (strcmp(fn, "strerror") == 0) {
        static const struct {
            int no;
            const char *msg;
        } errs[] = {
            {0, "Success"},
            {1, "Operation not permitted"},
            {2, "No such file or directory"},
            {5, "Input/output error"},
            {9, "Bad file descriptor"},
            {12, "Out of memory"},
            {13, "Permission denied"},
            {14, "Bad address"},
            {17, "File exists"},
            {22, "Invalid argument"},
            {24, "Too many open files"},
            {28, "No space left on device"},
            {29, "Illegal seek"},
        };
        if (g_strerror_buf == 0) {
            g_strerror_buf = heap_alloc(64);
        }
        if (g_strerror_buf == 0) {
            *out = 0;
            return 1;
        }
        const char *m = NULL;
        for (size_t i = 0; i < sizeof(errs) / sizeof(errs[0]);
             i++) {
            if (errs[i].no == (int)r->rcx) {
                m = errs[i].msg;
            }
        }
        char *b = (char *)(uintptr_t)g_strerror_buf;
        if (m != NULL) {
            size_t l = strlen(m);
            memcpy(b, m, l + 1);
        } else {
            const char *pre = "Unknown error ";
            size_t l = strlen(pre);
            memcpy(b, pre, l);
            int v = (int)r->rcx;
            char num[16];
            int nn = 0;
            if (v < 0) {
                b[l++] = '-';
                v = -v;
            }
            do {
                num[nn++] = (char)('0' + v % 10);
                v /= 10;
            } while (v != 0 && nn < 15);
            while (nn > 0) {
                b[l++] = num[--nn];
            }
            b[l] = '\0';
        }
        *out = (int64_t)g_strerror_buf;
        return 1;
    }
    /* ---- stdio: 書式つき ---- */
    if (strcmp(fn, "printf") == 0 || strcmp(fn, "vprintf") == 0) {
        int is_v = (fn[0] == 'v');
        gva va;
        gva_regs_ctx rc;
        gva_mem_ctx mc;
        if (is_v) {
            mc.base = r->rdx;
            mc.n = 0;
            va.next = gva_mem_next;
            va.ctx = &mc;
        } else {
            rc.r = r;
            rc.first = 2;
            rc.n = 0;
            va.next = gva_regs_next;
            va.ctx = &rc;
        }
        int total = crt_format(r->rcx, &va);
        if (total < 0 || total > (int)sizeof(g_fmt_out)) {
            *out = -1;
            return 1;
        }
        if (crt_deliver_stream(&g_crt_stdio[1], (size_t)total) !=
            0) {
            *out = -1;
            return 1;
        }
        *out = total;
        return 1;
    }
    if (strcmp(fn, "fprintf") == 0 ||
        strcmp(fn, "vfprintf") == 0) {
        int is_v = (fn[0] == 'v');
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 0) {
            *out = -1;
            return 1;
        }
        gva va;
        gva_regs_ctx rc;
        gva_mem_ctx mc;
        if (is_v) {
            mc.base = r->r8;
            mc.n = 0;
            va.next = gva_mem_next;
            va.ctx = &mc;
        } else {
            rc.r = r;
            rc.first = 3;
            rc.n = 0;
            va.next = gva_regs_next;
            va.ctx = &rc;
        }
        int total = crt_format(r->rdx, &va);
        if (total < 0 || total > (int)sizeof(g_fmt_out)) {
            *out = -1;
            return 1;
        }
        if (crt_deliver_stream(&g_crt_stdio[idx],
                               (size_t)total) != 0) {
            g_crt_stdio[idx].err = 1;
            *out = -1;
            return 1;
        }
        *out = total;
        return 1;
    }
    /* ---- UCRT の stdio 共通入口 (段階 C3) ---- */
    if (strcmp(fn, "__stdio_common_vfprintf") == 0) {
        /* (options, stream, format, locale, ap)。
         * options / locale はこの層の書式化では意味を
         * 持たない (ロケールは "C" 固定)。 */
        int idx = crt_file_index(r->rdx, 0);
        uint64_t ap = stack_arg(r, 5);
        if (idx < 0 || ap == 0) {
            *out = -1;
            return 1;
        }
        gva va;
        gva_mem_ctx mc;
        mc.base = ap;
        mc.n = 0;
        va.next = gva_mem_next;
        va.ctx = &mc;
        int total = crt_format(r->r8, &va);
        if (total < 0 || total > (int)sizeof(g_fmt_out)) {
            *out = -1;
            return 1;
        }
        if (crt_deliver_stream(&g_crt_stdio[idx],
                               (size_t)total) != 0) {
            g_crt_stdio[idx].err = 1;
            *out = -1;
            return 1;
        }
        *out = total;
        return 1;
    }
    if (strcmp(fn, "__stdio_common_vfwprintf") == 0) {
        int idx = crt_file_index(r->rdx, 0);
        uint64_t ap = stack_arg(r, 5);
        if (idx < 0 || ap == 0) {
            *out = -1;
            return 1;
        }
        int total = crt_format_wide(r->r8, ap);
        if (total < 0 || total > (int)sizeof(g_fmt_out)) {
            *out = -1;
            return 1;
        }
        if (crt_deliver_stream(&g_crt_stdio[idx],
                               (size_t)total) != 0) {
            g_crt_stdio[idx].err = 1;
            *out = -1;
            return 1;
        }
        *out = total;
        return 1;
    }
    if (strcmp(fn, "sprintf") == 0 || strcmp(fn, "vsprintf") == 0 ||
        strcmp(fn, "snprintf") == 0 || strcmp(fn, "_snprintf") == 0 ||
        strcmp(fn, "vsnprintf") == 0 ||
        strcmp(fn, "_vsnprintf") == 0) {
        int is_v = (fn[0] == 'v' || fn[1] == 'v');
        int bounded = (fn[0] == 's' && fn[1] == 'n') ||
                      fn[0] == '_' || is_v;
        int old_style = (fn[0] == '_');
        uint64_t dst = r->rcx;
        uint64_t fmt_ptr;
        size_t size = 0;
        gva va;
        gva_regs_ctx rc;
        gva_mem_ctx mc;
        if (!bounded) {
            fmt_ptr = r->rdx;
            if (is_v) {
                mc.base = r->r8;
                mc.n = 0;
                va.next = gva_mem_next;
                va.ctx = &mc;
            } else {
                rc.r = r;
                rc.first = 3;
                rc.n = 0;
                va.next = gva_regs_next;
                va.ctx = &rc;
            }
        } else {
            size = (size_t)r->rdx;
            fmt_ptr = r->r8;
            if (is_v) {
                mc.base = r->r9;
                mc.n = 0;
                va.next = gva_mem_next;
                va.ctx = &mc;
            } else {
                rc.r = r;
                rc.first = 4;
                rc.n = 0;
                va.next = gva_regs_next;
                va.ctx = &rc;
            }
        }
        int total = crt_format(fmt_ptr, &va);
        if (total < 0) {
            *out = -1;
            return 1;
        }
        if (!bounded) {
            if (total > (int)sizeof(g_fmt_out) ||
                !compat_ptr_ok(dst, (size_t)total + 1)) {
                *out = -1;
                return 1;
            }
            memcpy((void *)(uintptr_t)dst, g_fmt_out,
                   (size_t)total);
            ((char *)(uintptr_t)dst)[total] = '\0';
            *out = total;
            return 1;
        }
        if (size == 0) {
            *out = old_style ? -1 : total;
            return 1;
        }
        if (!compat_ptr_ok(dst, size)) {
            *out = -1;
            return 1;
        }
        if ((size_t)total < size) {
            memcpy((void *)(uintptr_t)dst, g_fmt_out,
                   (size_t)total);
            ((char *)(uintptr_t)dst)[total] = '\0';
            *out = total;
            return 1;
        }
        /* 切り捨て */
        if (old_style) {
            memcpy((void *)(uintptr_t)dst, g_fmt_out, size);
            *out = -1;
            return 1;
        }
        memcpy((void *)(uintptr_t)dst, g_fmt_out, size - 1);
        ((char *)(uintptr_t)dst)[size - 1] = '\0';
        *out = total;
        return 1;
    }
    /* ---- stdio: ストリーム ---- */
    if (strcmp(fn, "fopen") == 0) {
        int idx = crt_open_stream(r->rcx, r->rdx);
        *out = (idx < 0) ? 0 : (int64_t)crt_file_va(idx);
        return 1;
    }
    if (strcmp(fn, "fclose") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 3) {
            *out = -1;
            return 1;
        }
        crt_close_stream(idx);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "fread") == 0 || strcmp(fn, "fwrite") == 0) {
        int is_write = (fn[1] == 'w');
        int idx = crt_file_index(r->r9, 0);
        if (idx < 0) {
            *out = 0;
            return 1;
        }
        crt_stdio *st = &g_crt_stdio[idx];
        uint64_t size = r->rdx, nmemb = r->r8;
        if (size == 0 || nmemb == 0) {
            *out = 0;
            return 1;
        }
        uint64_t total = size * nmemb;
        if (total / size != nmemb || total > (1ULL << 31)) {
            *out = 0;
            return 1;
        }
        if (is_write) {
            int64_t w = crt_stream_write(st, r->rcx,
                                         (size_t)total);
            if (w < 0) {
                st->err = 1;
                *out = 0;
                return 1;
            }
            *out = (int64_t)((uint64_t)w / size);
            return 1;
        }
        uint64_t done = 0;
        uint64_t dst = r->rcx;
        if (st->has_unget && total >= 1) {
            if (!compat_ptr_ok(dst, 1)) {
                *out = 0;
                return 1;
            }
            *(uint8_t *)(uintptr_t)dst = st->unget;
            st->has_unget = 0;
            done = 1;
        }
        if (total > done) {
            int64_t rd = crt_stream_read(st, dst + done,
                                         (size_t)(total - done));
            if (rd < 0) {
                st->err = 1;
                *out = (int64_t)(done / size);
                return 1;
            }
            done += (uint64_t)rd;
            if ((uint64_t)rd == 0 || done < total) {
                /* 末尾まで読んだ印 (ファイルのみ判定可能) */
                if (st->fd > 2) {
                    pe_file *f = pe_file_of(st->fd);
                    if (f != NULL && f->off >= f->size) {
                        st->eof = 1;
                    }
                }
            }
        }
        *out = (int64_t)(done / size);
        return 1;
    }
    if (strcmp(fn, "fseek") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 0 || g_crt_stdio[idx].fd <= 2) {
            crt_set_errno(29);
            *out = -1;
            return 1;
        }
        pe_file *f = pe_file_of(g_crt_stdio[idx].fd);
        if (f == NULL) {
            *out = -1;
            return 1;
        }
        int64_t base;
        if ((int32_t)r->r8 == 0) { /* SEEK_SET */
            base = 0;
        } else if ((int32_t)r->r8 == 1) { /* SEEK_CUR */
            base = (int64_t)f->off;
        } else if ((int32_t)r->r8 == 2) { /* SEEK_END */
            base = (int64_t)((f->wbuf != 0 ||
                              f->write_mode == 2)
                                 ? f->wlen
                                 : f->size);
        } else {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        int64_t np = base + (int64_t)r->rdx;
        if (np < 0) {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        f->off = (size_t)np;
        g_crt_stdio[idx].eof = 0;
        g_crt_stdio[idx].has_unget = 0;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "ftell") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 0 || g_crt_stdio[idx].fd <= 2) {
            *out = -1;
            return 1;
        }
        pe_file *f = pe_file_of(g_crt_stdio[idx].fd);
        *out = (f != NULL) ? (int64_t)f->off : -1;
        return 1;
    }
    if (strcmp(fn, "rewind") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx >= 3) {
            pe_file *f = pe_file_of(g_crt_stdio[idx].fd);
            if (f != NULL) {
                f->off = 0;
            }
            g_crt_stdio[idx].eof = 0;
            g_crt_stdio[idx].err = 0;
            g_crt_stdio[idx].has_unget = 0;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "fflush") == 0) {
        if (r->rcx == 0) {
            *out = 0;
            return 1;
        }
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 0) {
            *out = -1;
            return 1;
        }
        if (g_crt_stdio[idx].fd > 2) {
            pe_file *f = pe_file_of(g_crt_stdio[idx].fd);
            if (f != NULL) {
                pe_file_flush(f);
            }
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "feof") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        *out = (idx >= 0 && g_crt_stdio[idx].eof) ? 1 : 0;
        return 1;
    }
    if (strcmp(fn, "ferror") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        *out = (idx >= 0 && g_crt_stdio[idx].err) ? 1 : 0;
        return 1;
    }
    if (strcmp(fn, "clearerr") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx >= 0) {
            g_crt_stdio[idx].eof = 0;
            g_crt_stdio[idx].err = 0;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "fgetc") == 0 || strcmp(fn, "getc") == 0 ||
        strcmp(fn, "getchar") == 0) {
        int idx = (fn[0] == 'g' && fn[1] == 'e' && fn[2] == 't' &&
                   fn[3] == 'c' && fn[4] == 'h')
                      ? 0
                      : crt_file_index(r->rcx, 0);
        if (idx < 0) {
            *out = -1;
            return 1;
        }
        crt_stdio *st = &g_crt_stdio[idx];
        if (st->has_unget) {
            st->has_unget = 0;
            *out = st->unget;
            return 1;
        }
        uint8_t b = 0;
        uint64_t cell = heap_alloc(1);
        if (cell == 0) {
            *out = -1;
            return 1;
        }
        int64_t rd = crt_stream_read(st, cell, 1);
        if (rd == 1) {
            b = *(const uint8_t *)(uintptr_t)cell;
            *out = b;
        } else {
            if (rd == 0) {
                st->eof = 1;
            } else {
                st->err = 1;
            }
            *out = -1;
        }
        heap_free(cell);
        return 1;
    }
    if (strcmp(fn, "ungetc") == 0) {
        int idx = crt_file_index(r->rdx, 0);
        if (idx < 0 || (int32_t)r->rcx == -1) {
            *out = -1;
            return 1;
        }
        crt_stdio *st = &g_crt_stdio[idx];
        if (st->has_unget) {
            *out = -1;
            return 1;
        }
        st->has_unget = 1;
        st->unget = (uint8_t)r->rcx;
        st->eof = 0;
        *out = (uint8_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "fgets") == 0) {
        int idx = crt_file_index(r->r8, 0);
        int n = (int32_t)r->rdx;
        if (idx < 0 || n <= 0 ||
            !compat_ptr_ok(r->rcx, 1)) {
            *out = 0;
            return 1;
        }
        crt_stdio *st = &g_crt_stdio[idx];
        char *d = (char *)(uintptr_t)r->rcx;
        int o = 0;
        if (st->has_unget && n > 1) {
            d[o++] = (char)st->unget;
            st->has_unget = 0;
            if (d[o - 1] == '\n') {
                d[o] = '\0';
                *out = (int64_t)r->rcx;
                return 1;
            }
        }
        while (o < n - 1) {
            uint64_t cell = heap_alloc(1);
            if (cell == 0) {
                break;
            }
            int64_t rd = crt_stream_read(st, cell, 1);
            if (rd != 1) {
                if (rd == 0) {
                    st->eof = 1;
                } else {
                    st->err = 1;
                }
                heap_free(cell);
                break;
            }
            char c = *(const char *)(uintptr_t)cell;
            heap_free(cell);
            if (!compat_ptr_ok(r->rcx + (uint64_t)o, 1)) {
                break;
            }
            d[o++] = c;
            if (c == '\n') {
                break;
            }
        }
        if (o == 0) {
            *out = 0;
            return 1;
        }
        d[o] = '\0';
        *out = (int64_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "fputc") == 0 || strcmp(fn, "putc") == 0 ||
        strcmp(fn, "putchar") == 0) {
        int idx = (fn[0] == 'p' && fn[1] == 'u' && fn[2] == 't' &&
                   fn[3] == 'c' && fn[4] == 'h')
                      ? 1
                      : crt_file_index(r->rdx, 0);
        if (idx < 0) {
            *out = -1;
            return 1;
        }
        uint64_t cell = heap_alloc(1);
        if (cell == 0) {
            *out = -1;
            return 1;
        }
        *(uint8_t *)(uintptr_t)cell = (uint8_t)r->rcx;
        int64_t w = crt_stream_write(&g_crt_stdio[idx], cell, 1);
        heap_free(cell);
        *out = (w == 1) ? (uint8_t)r->rcx : -1;
        return 1;
    }
    if (strcmp(fn, "fputs") == 0 || strcmp(fn, "puts") == 0) {
        int is_puts = (fn[0] == 'p');
        int idx = is_puts ? 1 : crt_file_index(r->rdx, 0);
        if (idx < 0) {
            *out = -1;
            return 1;
        }
        size_t l = guest_strlen(r->rcx, 1048576);
        if (l >= 1048576) {
            *out = -1;
            return 1;
        }
        crt_stdio *st = &g_crt_stdio[idx];
        if (crt_stream_write(st, r->rcx, l) < 0) {
            st->err = 1;
            *out = -1;
            return 1;
        }
        if (is_puts) {
            uint64_t cell = heap_alloc(1);
            if (cell != 0) {
                *(uint8_t *)(uintptr_t)cell = '\n';
                crt_stream_write(st, cell, 1);
                heap_free(cell);
            }
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "perror") == 0) {
        if (r->rcx != 0) {
            size_t l = guest_strlen(r->rcx, 4096);
            if (l > 0 && l < 4096) {
                write_out((const char *)(uintptr_t)r->rcx, l);
                write_out(": ", 2);
            }
        }
        int e = crt_get_errno();
        /* strerror 相当を標準エラーへ */
        char buf[64];
        const char *m = "Unknown error";
        if (e == 0) {
            m = "Success";
        } else if (e == 2) {
            m = "No such file or directory";
        } else if (e == 13) {
            m = "Permission denied";
        } else if (e == 22) {
            m = "Invalid argument";
        } else if (e == 24) {
            m = "Too many open files";
        } else if (e == 28) {
            m = "No space left on device";
        }
        size_t ml = strlen(m);
        memcpy(buf, m, ml);
        buf[ml++] = '\n';
        write_out(buf, ml);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "remove") == 0) {
        char name[256];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) !=
            0) {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        if (pe_path_protected(name)) {
            crt_set_errno(13);
            *out = -1;
            return 1;
        }
        if (vfs_delete(name) != 0) {
            crt_set_errno(2);
            *out = -1;
            return 1;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "rename") == 0) {
        char src[256], dst[256];
        if (guest_copy_in_str(r->rcx, src, sizeof(src)) != 0 ||
            guest_copy_in_str(r->rdx, dst, sizeof(dst)) != 0) {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        if (pe_path_protected(src) || pe_path_protected(dst)) {
            crt_set_errno(13);
            *out = -1;
            return 1;
        }
        if (vfs_exists(dst) == 1) {
            crt_set_errno(17);
            *out = -1;
            return 1;
        }
        size_t len = 0;
        const char *data = vfs_read_ptr(src, &len);
        if (data == NULL) {
            crt_set_errno(2);
            *out = -1;
            return 1;
        }
        if (vfs_write(dst, data, len) != 0) {
            crt_set_errno(28);
            *out = -1;
            return 1;
        }
        vfs_delete(src);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_fileno") == 0) {
        int idx = crt_file_index(r->rcx, 1);
        *out = (idx >= 0) ? (int64_t)g_crt_stdio[idx].fd : -1;
        return 1;
    }
    if (strcmp(fn, "_get_osfhandle") == 0) {
        crt_stdio *st = crt_stdio_by_fd(r->rcx);
        *out = (st != NULL) ? (int64_t)st->fd : -1;
        return 1;
    }
    if (strcmp(fn, "fgetpos") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 0 || g_crt_stdio[idx].fd <= 2 ||
            !compat_ptr_ok(r->rdx, 8)) {
            *out = -1;
            return 1;
        }
        pe_file *f = pe_file_of(g_crt_stdio[idx].fd);
        if (f == NULL) {
            *out = -1;
            return 1;
        }
        *(int64_t *)(uintptr_t)r->rdx = (int64_t)f->off;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "fsetpos") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        if (idx < 0 || g_crt_stdio[idx].fd <= 2 ||
            !compat_ptr_ok(r->rdx, 8)) {
            *out = -1;
            return 1;
        }
        pe_file *f = pe_file_of(g_crt_stdio[idx].fd);
        if (f == NULL) {
            *out = -1;
            return 1;
        }
        int64_t np = *(const int64_t *)(uintptr_t)r->rdx;
        if (np < 0) {
            *out = -1;
            return 1;
        }
        f->off = (size_t)np;
        g_crt_stdio[idx].eof = 0;
        g_crt_stdio[idx].has_unget = 0;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "setvbuf") == 0) {
        int idx = crt_file_index(r->rcx, 0);
        /* バッファリング方式は助言として受ける (この層は
         * 常に無バッファ相当で正しく動く)。 */
        *out = (idx >= 0) ? 0 : -1;
        return 1;
    }
    /* ---- 低レベル fd ---- */
    if (strcmp(fn, "_open") == 0) {
        char name[256];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) !=
            0) {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        if (pe_path_protected(name)) {
            crt_set_errno(13);
            *out = -1;
            return 1;
        }
        uint32_t oflag = (uint32_t)r->rdx;
        int acc = (int)(oflag & 3);
        int idx = -1;
        for (int i = 3; i < PE_CRT_IOB_COUNT; i++) {
            if (!g_crt_stdio[i].used) {
                idx = i;
                break;
            }
        }
        if (idx < 0) {
            crt_set_errno(24);
            *out = -1;
            return 1;
        }
        int creat = (oflag & 0x0100) != 0;
        int excl = (oflag & 0x0400) != 0;
        int trunc = (oflag & 0x0200) != 0;
        int append = (oflag & 0x0008) != 0;
        if (excl && creat && vfs_exists(name) == 1) {
            crt_set_errno(17);
            *out = -1;
            return 1;
        }
        int err = 0;
        pe_file *f = NULL;
        if (append) {
            f = pe_vfs_open(name, PE_OPEN_APPEND, &err);
            if (f != NULL && acc == 2) {
                f->write_mode = 2;
                f->off = 0;
            }
        } else if (acc == 0) {
            f = pe_vfs_open(name, PE_OPEN_READ, &err);
        } else if (creat) {
            f = pe_vfs_open(name, PE_OPEN_RW_CREATE, &err);
            if (f != NULL && acc == 1) {
                f->write_mode = 1;
            }
            if (f != NULL && trunc) {
                f->wlen = 0;
                f->size = 0;
                f->off = 0;
            }
        } else {
            f = pe_vfs_open(name, PE_OPEN_RW_EXIST, &err);
            if (f != NULL && acc == 1) {
                f->write_mode = 1;
            }
            if (f != NULL && trunc) {
                f->wlen = 0;
                f->size = 0;
                f->off = 0;
            }
        }
        if (f == NULL) {
            crt_set_errno(err == 4 ? 24 : 2);
            *out = -1;
            return 1;
        }
        uint64_t h = pe_file_handle(f);
        crt_stdio *st = &g_crt_stdio[idx];
        st->used = 1;
        st->raw = 1;
        st->fd = h;
        st->eof = 0;
        st->err = 0;
        st->has_unget = 0;
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "_close") == 0) {
        crt_stdio *st = crt_stdio_by_fd(r->rcx);
        if (st == NULL || r->rcx <= 2) {
            crt_set_errno(9);
            *out = -1;
            return 1;
        }
        int idx = (int)(st - g_crt_stdio);
        crt_close_stream(idx);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_read") == 0 || strcmp(fn, "_write") == 0) {
        int is_write = (fn[1] == 'w');
        crt_stdio *st = crt_stdio_by_fd(r->rcx);
        if (st == NULL) {
            crt_set_errno(9);
            *out = -1;
            return 1;
        }
        int64_t n = is_write
                        ? crt_stream_write(st, r->rdx,
                                           (size_t)r->r8)
                        : crt_stream_read(st, r->rdx,
                                          (size_t)r->r8);
        if (n < 0) {
            crt_set_errno(9);
            *out = -1;
            return 1;
        }
        *out = n;
        return 1;
    }
    if (strcmp(fn, "_lseek") == 0) {
        crt_stdio *st = crt_stdio_by_fd(r->rcx);
        if (st == NULL || st->fd <= 2) {
            crt_set_errno(29);
            *out = -1;
            return 1;
        }
        pe_file *f = pe_file_of(st->fd);
        if (f == NULL) {
            *out = -1;
            return 1;
        }
        int64_t base;
        if ((int32_t)r->r8 == 0) {
            base = 0;
        } else if ((int32_t)r->r8 == 1) {
            base = (int64_t)f->off;
        } else if ((int32_t)r->r8 == 2) {
            base = (int64_t)((f->wbuf != 0 ||
                              f->write_mode == 2)
                                 ? f->wlen
                                 : f->size);
        } else {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        int64_t np = base + (int64_t)r->rdx;
        if (np < 0) {
            crt_set_errno(22);
            *out = -1;
            return 1;
        }
        f->off = (size_t)np;
        st->eof = 0;
        st->has_unget = 0;
        *out = np;
        return 1;
    }
    if (strcmp(fn, "_isatty") == 0) {
        *out = (r->rcx <= 2) ? 1 : 0;
        return 1;
    }
    /* ---- 起動・終了 ---- */
    if (strcmp(fn, "__getmainargs") == 0) {
        if (!compat_ptr_ok(r->rcx, 4) ||
            !compat_ptr_ok(r->rdx, 8) ||
            !compat_ptr_ok(r->r8, 8)) {
            *out = -1;
            return 1;
        }
        if (crt_build_args((int)r->r9) != 0) {
            *out = -1;
            return 1;
        }
        *(int32_t *)(uintptr_t)r->rcx = g_argc;
        *(uint64_t *)(uintptr_t)r->rdx = g_argv_va;
        *(uint64_t *)(uintptr_t)r->r8 = g_envp_va;
        uint64_t si = stack_arg(r, 5);
        if (si != 0 && compat_ptr_ok(si, 4)) {
            uint64_t cd = crtdata_va();
            *(int32_t *)(uintptr_t)si =
                (cd != 0)
                    ? *(const int32_t *)(uintptr_t)(
                          cd + PE_CRT_OFF_FMODE)
                    : 0;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "atexit") == 0) {
        if (r->rcx == 0 || !compat_ptr_ok(r->rcx, 1) ||
            g_atexit_len >= PE_ATEXIT_MAX) {
            *out = -1;
            return 1;
        }
        g_atexit[g_atexit_len++] = r->rcx;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "exit") == 0) {
        crt_begin_exit((uint32_t)r->rcx, 1);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_exit") == 0 || strcmp(fn, "_Exit") == 0) {
        compat_exit_pending = 1;
        compat_exit_code = (int)(r->rcx & 0x7FFFFFFF);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_cexit") == 0) {
        crt_begin_exit(0, 0);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_c_exit") == 0) {
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "abort") == 0) {
        compat_exit_pending = 1;
        compat_exit_code = 3;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_initterm") == 0 ||
        strcmp(fn, "_initterm_e") == 0) {
        int e = (fn[9] == '_');
        if (crt_begin_initterm(r->rcx, r->rdx, e) < 0) {
            crt_set_errno(22);
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "__setusermatherr") == 0) {
        g_matherr_fn = r->rcx;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "__p__fmode") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_FMODE)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "__p__commode") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_COMMODE)
                         : 0;
        return 1;
    }
    /* ---- UCRT の __p__* と起動列 (段階 C3) ----
     * __p__* は CRT データページ内の実体のアドレスを
     * 返す。ゲスト側 CRT が実体へ argc / argv を書き
     * 込む形で起動列が進む。 */
    if (strcmp(fn, "__p___argc") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_ARGC)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "__p___argv") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_ARGVP)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "__p___wargv") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_WARGVP)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "__p__environ") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_ENVIRON)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "__p__wenviron") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_WENVIRON)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "_configure_narrow_argv") == 0 ||
        strcmp(fn, "_configure_wide_argv") == 0) {
        /* 実物ではこの関数がコマンドラインを解析して
         * __argc / __argv (wide では __wargv) の実体を
         * 埋める。ここでも同じ役割を担い、モード
         * (2 = 展開あり) を wild として解析し、実体へ
         * 反映する。モード値自体も保持する。 */
        int wide = (fn[12] != 'n');
        if (wide) {
            g_argv_mode_wide = (int)r->rcx;
        } else {
            g_argv_mode_narrow = (int)r->rcx;
        }
        if (crt_build_args((int)r->rcx == 2) != 0) {
            *out = -1;
            return 1;
        }
        if (wide && crt_build_wargv() != 0) {
            *out = -1;
            return 1;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_initialize_narrow_environment") == 0) {
        *out = (crt_build_envp() == 0) ? 0 : -1;
        return 1;
    }
    if (strcmp(fn, "_initialize_wide_environment") == 0) {
        *out = (crt_build_wenvp() == 0) ? 0 : -1;
        return 1;
    }
    if (strcmp(fn, "_crt_atexit") == 0) {
        if (r->rcx == 0 || !compat_ptr_ok(r->rcx, 1) ||
            g_atexit_len >= PE_ATEXIT_MAX) {
            *out = -1;
            return 1;
        }
        g_atexit[g_atexit_len++] = r->rcx;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_crt_at_quick_exit") == 0) {
        /* 登録は保持する。quick_exit 自体が未対応の
         * ため、登録関数は実行されない (pe.h 明記)。 */
        if (r->rcx == 0 || !compat_ptr_ok(r->rcx, 1) ||
            g_quick_atexit_len >= PE_QUICK_ATEXIT_MAX) {
            *out = -1;
            return 1;
        }
        g_quick_atexit[g_quick_atexit_len++] = r->rcx;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_set_invalid_parameter_handler") == 0) {
        /* 保持のみ (呼ぶ経路は無い。pe.h 明記)。旧
         * ハンドラを返す。 */
        *out = (int64_t)g_invalid_param_handler;
        g_invalid_param_handler = r->rcx;
        return 1;
    }
    if (strcmp(fn, "_fpreset") == 0) {
        /* 浮動小数点の制御状態を変える API がこの層
         * に無いため、状態は常時既定。戻す仕事は無い
         * (pe.h 明記)。 */
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_set_new_mode") == 0) {
        /* 旧モードを返して保持する。malloc 失敗時の
         * 動作はこの層では NULL 返却のみ (pe.h)。 */
        *out = g_new_mode;
        g_new_mode = (int)r->rcx;
        return 1;
    }
    if (strcmp(fn, "__acrt_iob_func") == 0) {
        uint64_t cd = crtdata_va();
        uint32_t idx = (uint32_t)r->rcx;
        *out = (cd != 0 && idx < PE_CRT_IOB_COUNT)
                   ? (int64_t)(cd + PE_CRT_OFF_IOB +
                               (uint64_t)idx * PE_CRT_IOB_SIZE)
                   : 0;
        return 1;
    }
    if (strcmp(fn, "_errno") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_ERRNO)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "_set_errno") == 0) {
        crt_set_errno((int)r->rcx);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_get_errno") == 0) {
        if (r->rcx != 0 && compat_ptr_ok(r->rcx, 4)) {
            *(int32_t *)(uintptr_t)r->rcx = crt_get_errno();
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "signal") == 0) {
        int sig = (int)r->rcx;
        if (sig < 0 || sig >= 32) {
            *out = -1;
            return 1;
        }
        uint64_t old = g_signals[sig];
        g_signals[sig] = r->rdx;
        *out = (int64_t)old;
        return 1;
    }
    if (strcmp(fn, "raise") == 0) {
        int sig = (int)r->rcx;
        uint64_t h = (sig >= 0 && sig < 32) ? g_signals[sig]
                                            : 0;
        if (h == 1) { /* SIG_IGN */
            *out = 0;
            return 1;
        }
        if (h == 0) { /* SIG_DFL: 致命的シグナルは終了 */
            if (sig == 2 || sig == 4 || sig == 8 ||
                sig == 11 || sig == 15 || sig == 22) {
                compat_exit_pending = 1;
                compat_exit_code = 3;
            }
            *out = 0;
            return 1;
        }
        crt_begin_raise(sig, h);
        *out = 0;
        return 1;
    }
    /* ---- 時刻 ---- */
    if (strcmp(fn, "_tzset") == 0) {
        /* TZ を読むが、タイムゾーンデータベースが
         * 無いため UTC として確定させる。名前だけは
         * TZ の先頭名 (英字の並び) を _tzname へ採用
         * する (pe.h 明記)。 */
        uint64_t cd = crtdata_va();
        if (cd != 0) {
            const char *tz = NULL;
            for (int e = 0; e < PE_MAX_ENV; e++) {
                if (g_pe_env[e].used &&
                    strcmp(g_pe_env[e].name, "TZ") == 0) {
                    tz = g_pe_env[e].value;
                }
            }
            char name[64];
            size_t nl = 0;
            if (tz != NULL) {
                while (tz[nl] != '\0' && nl < 63 &&
                       ((tz[nl] >= 'A' && tz[nl] <= 'Z') ||
                        (tz[nl] >= 'a' && tz[nl] <= 'z'))) {
                    name[nl] = tz[nl];
                    nl++;
                }
            }
            if (nl == 0) {
                memcpy(name, "UTC", 3);
                nl = 3;
            }
            name[nl] = '\0';
            char *dst = (char *)(uintptr_t)(
                cd + PE_CRT_OFF_TZNAME_STR);
            memcpy(dst, name, nl + 1);
            memcpy(dst + 64, name, nl + 1);
            *(int32_t *)(uintptr_t)(cd + PE_CRT_OFF_DAYLIGHT) =
                0;
            *(int64_t *)(uintptr_t)(cd + PE_CRT_OFF_TIMEZONE) =
                0;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "time") == 0 || strcmp(fn, "_time64") == 0) {
        uint64_t t = (g_pe_io.unix_time != NULL)
                         ? g_pe_io.unix_time()
                         : 0;
        if (r->rcx != 0 && compat_ptr_ok(r->rcx, 8)) {
            *(uint64_t *)(uintptr_t)r->rcx = t;
        }
        *out = (int64_t)t;
        return 1;
    }
    if (strcmp(fn, "clock") == 0) {
        *out = (g_pe_io.tick_ms != NULL)
                   ? (int64_t)g_pe_io.tick_ms()
                   : 0;
        return 1;
    }
    if (strcmp(fn, "gmtime") == 0 ||
        strcmp(fn, "_gmtime64") == 0 ||
        strcmp(fn, "localtime") == 0 ||
        strcmp(fn, "_localtime64") == 0) {
        if (!compat_ptr_ok(r->rcx, 8)) {
            *out = 0;
            return 1;
        }
        uint64_t t = *(const uint64_t *)(uintptr_t)r->rcx;
        uint64_t cd = crtdata_va();
        if (cd == 0) {
            *out = 0;
            return 1;
        }
        int32_t *tm =
            (int32_t *)(uintptr_t)(cd + PE_CRT_OFF_TM);
        unix_to_tm(t, tm);
        *out = (int64_t)(cd + PE_CRT_OFF_TM);
        return 1;
    }
    if (strcmp(fn, "mktime") == 0 ||
        strcmp(fn, "_mktime64") == 0) {
        if (!compat_ptr_ok(r->rcx, 36)) {
            *out = -1;
            return 1;
        }
        int32_t *tm = (int32_t *)(uintptr_t)r->rcx;
        int64_t mon = tm[4];
        int64_t year = tm[5];
        year += mon / 12;
        mon %= 12;
        if (mon < 0) {
            mon += 12;
            year -= 1;
        }
        int64_t days = days_from_civil(year + 1900, mon + 1,
                                       1) +
                       (tm[3] - 1);
        int64_t t = days * 86400 + (int64_t)tm[2] * 3600 +
                    (int64_t)tm[1] * 60 + tm[0];
        unix_to_tm((uint64_t)t, tm);
        *out = t;
        return 1;
    }
    if (strcmp(fn, "strftime") == 0) {
        if (!compat_ptr_ok(r->r9, 36) ||
            r->rcx == 0) {
            *out = 0;
            return 1;
        }
        const int32_t *tm =
            (const int32_t *)(uintptr_t)r->r9;
        char fmtb[128];
        if (guest_copy_in_str(r->r8, fmtb, sizeof(fmtb)) !=
            0) {
            *out = 0;
            return 1;
        }
        static const char *const wday_s[] = {
            "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
        static const char *const wday_l[] = {
            "Sunday",   "Monday", "Tuesday", "Wednesday",
            "Thursday", "Friday", "Saturday"};
        static const char *const mon_s[] = {
            "Jan", "Feb", "Mar", "Apr", "May", "Jun",
            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        static const char *const mon_l[] = {
            "January", "February", "March",     "April",
            "May",     "June",     "July",      "August",
            "September", "October", "November", "December"};
        char ob[512];
        size_t o = 0;
        int bad = 0;
        for (size_t i = 0; fmtb[i] != '\0' && !bad; i++) {
            char tmp[32];
            const char *ins = tmp;
            size_t il = 0;
            tmp[0] = '\0';
            if (fmtb[i] != '%') {
                tmp[0] = fmtb[i];
                tmp[1] = '\0';
                il = 1;
            } else {
                i++;
                char c = fmtb[i];
                int v = 0;
                switch (c) {
                case 'Y':
                    crt_dec(tmp, tm[5] + 1900, 4, '0');
                    break;
                case 'y':
                    crt_dec(tmp, (tm[5] + 1900) % 100, 2,
                            '0');
                    break;
                case 'm':
                    crt_dec(tmp, tm[4] + 1, 2, '0');
                    break;
                case 'd':
                    crt_dec(tmp, tm[3], 2, '0');
                    break;
                case 'e':
                    crt_dec(tmp, tm[3], 2, ' ');
                    break;
                case 'H':
                    crt_dec(tmp, tm[2], 2, '0');
                    break;
                case 'I':
                    v = tm[2] % 12;
                    if (v == 0) {
                        v = 12;
                    }
                    crt_dec(tmp, v, 2, '0');
                    break;
                case 'M':
                    crt_dec(tmp, tm[1], 2, '0');
                    break;
                case 'S':
                    crt_dec(tmp, tm[0], 2, '0');
                    break;
                case 'j':
                    crt_dec(tmp, tm[7] + 1, 3, '0');
                    break;
                case 'p':
                    ins = (tm[2] < 12) ? "AM" : "PM";
                    break;
                case 'a':
                    ins = (tm[6] >= 0 && tm[6] < 7)
                              ? wday_s[tm[6]]
                              : "?";
                    break;
                case 'A':
                    ins = (tm[6] >= 0 && tm[6] < 7)
                              ? wday_l[tm[6]]
                              : "?";
                    break;
                case 'b':
                case 'h':
                    ins = (tm[4] >= 0 && tm[4] < 12)
                              ? mon_s[tm[4]]
                              : "?";
                    break;
                case 'B':
                    ins = (tm[4] >= 0 && tm[4] < 12)
                              ? mon_l[tm[4]]
                              : "?";
                    break;
                case 'w':
                    crt_dec(tmp, tm[6], 0, '0');
                    break;
                case 'u':
                    v = (tm[6] == 0) ? 7 : tm[6];
                    crt_dec(tmp, v, 0, '0');
                    break;
                case '%':
                    tmp[0] = '%';
                    tmp[1] = '\0';
                    break;
                default:
                    bad = 1;
                    break;
                }
                if (ins == tmp) {
                    il = strlen(tmp);
                } else {
                    il = strlen(ins);
                }
            }
            if (o + il >= sizeof(ob)) {
                bad = 1;
                break;
            }
            memcpy(ob + o, ins, il);
            o += il;
        }
        if (bad || o + 1 > (size_t)r->rdx ||
            !compat_ptr_ok(r->rcx, o + 1)) {
            *out = 0;
            return 1;
        }
        memcpy((void *)(uintptr_t)r->rcx, ob, o);
        ((char *)(uintptr_t)r->rcx)[o] = '\0';
        *out = (int64_t)o;
        return 1;
    }
    /* ---- 変換 ---- */
    if (strcmp(fn, "atoi") == 0 || strcmp(fn, "atol") == 0 ||
        strcmp(fn, "atoll") == 0) {
        char buf[256];
        if (guest_copy_in_str(r->rcx, buf, sizeof(buf)) !=
            0) {
            *out = 0;
            return 1;
        }
        size_t used = 0;
        uint64_t v = crt_strto(buf, 10, &used);
        /* atoi / atol は 32 ビット、atoll は 64 ビット */
        *out = (fn[3] == 'l' && fn[4] == 'l')
                   ? (int64_t)v
                   : (int64_t)(int32_t)v;
        return 1;
    }
    if (strcmp(fn, "strtol") == 0 ||
        strcmp(fn, "strtoul") == 0 ||
        strcmp(fn, "strtoll") == 0 ||
        strcmp(fn, "strtoull") == 0) {
        int wide = (fn[5] == 'l' && fn[6] == 'l') ||
                   fn[7] == 'l';
        int unsig = (fn[5] == 'u');
        char buf[512];
        if (guest_copy_in_str(r->rcx, buf, sizeof(buf)) !=
            0) {
            *out = 0;
            return 1;
        }
        size_t used = 0;
        uint64_t v = crt_strto(buf, (int)r->r8, &used);
        if (r->rdx != 0 && compat_ptr_ok(r->rdx, 8)) {
            *(uint64_t *)(uintptr_t)r->rdx =
                r->rcx + (used != 0 ? used : 0);
        }
        if (!wide) {
            /* long は 32 ビットとして範囲を丸める */
            if (unsig) {
                if ((int64_t)v < 0) {
                    v = 0xFFFFFFFFULL;
                } else if (v > 0xFFFFFFFFULL) {
                    v = 0xFFFFFFFFULL;
                }
                *out = (int64_t)(uint32_t)v;
            } else {
                int64_t sv = (int64_t)v;
                if (sv > 2147483647LL) {
                    sv = 2147483647LL;
                }
                if (sv < -2147483647LL - 1) {
                    sv = -2147483647LL - 1;
                }
                *out = (int64_t)(int32_t)sv;
            }
            return 1;
        }
        *out = (int64_t)v;
        return 1;
    }
    if (strcmp(fn, "abs") == 0 || strcmp(fn, "labs") == 0 ||
        strcmp(fn, "llabs") == 0) {
        if (fn[0] == 'l' && fn[1] == 'l') {
            int64_t v = (int64_t)r->rcx;
            *out = (v < 0) ? -v : v;
        } else {
            int32_t v = (int32_t)r->rcx;
            *out = (v < 0) ? -(int64_t)v : v;
        }
        return 1;
    }
    if (strcmp(fn, "div") == 0 || strcmp(fn, "ldiv") == 0) {
        int32_t n = (int32_t)r->rcx;
        int32_t d = (int32_t)r->rdx;
        int32_t q = 0, rem = 0;
        if (d != 0) {
            q = n / d;
            rem = n - q * d;
        }
        *out = (int64_t)((uint32_t)q |
                         ((uint64_t)(uint32_t)rem << 32));
        return 1;
    }
    if (strcmp(fn, "getenv") == 0) {
        char name[32];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) !=
            0) {
            *out = 0;
            return 1;
        }
        *out = 0;
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (g_pe_env[i].used &&
                strcmp(g_pe_env[i].name, name) == 0) {
                int slot = g_getenv_rot;
                g_getenv_rot = (g_getenv_rot + 1) & 3;
                if (g_getenv_bufs[slot] == 0) {
                    g_getenv_bufs[slot] = heap_alloc(64);
                }
                if (g_getenv_bufs[slot] != 0) {
                    size_t l = strlen(g_pe_env[i].value);
                    memcpy((void *)(uintptr_t)
                               g_getenv_bufs[slot],
                           g_pe_env[i].value, l + 1);
                    *out = (int64_t)g_getenv_bufs[slot];
                }
                break;
            }
        }
        return 1;
    }
    if (strcmp(fn, "_putenv") == 0) {
        char buf[128];
        if (guest_copy_in_str(r->rcx, buf, sizeof(buf)) !=
            0) {
            *out = -1;
            return 1;
        }
        char *eq = NULL;
        for (int i = 0; buf[i] != '\0'; i++) {
            if (buf[i] == '=') {
                eq = buf + i;
                break;
            }
        }
        if (eq == NULL || eq == buf) {
            *out = -1;
            return 1;
        }
        *eq = '\0';
        const char *value = eq + 1;
        if (*value == '\0') {
            for (int i = 0; i < PE_MAX_ENV; i++) {
                if (g_pe_env[i].used &&
                    strcmp(g_pe_env[i].name, buf) == 0) {
                    g_pe_env[i].used = 0;
                }
            }
            *out = 0;
            return 1;
        }
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (g_pe_env[i].used &&
                strcmp(g_pe_env[i].name, buf) == 0) {
                size_t vl = strlen(value);
                if (vl > 63) {
                    vl = 63;
                }
                memcpy(g_pe_env[i].value, value, vl);
                g_pe_env[i].value[vl] = '\0';
                *out = 0;
                return 1;
            }
        }
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (!g_pe_env[i].used) {
                g_pe_env[i].used = 1;
                size_t nl = strlen(buf);
                if (nl > 31) {
                    nl = 31;
                }
                memcpy(g_pe_env[i].name, buf, nl);
                g_pe_env[i].name[nl] = '\0';
                size_t vl = strlen(value);
                if (vl > 63) {
                    vl = 63;
                }
                memcpy(g_pe_env[i].value, value, vl);
                g_pe_env[i].value[vl] = '\0';
                *out = 0;
                return 1;
            }
        }
        *out = -1;
        return 1;
    }
    if (strcmp(fn, "setlocale") == 0) {
        if (g_locale_buf == 0) {
            g_locale_buf = heap_alloc(2);
            if (g_locale_buf != 0) {
                *(char *)(uintptr_t)g_locale_buf = 'C';
                ((char *)(uintptr_t)g_locale_buf)[1] = '\0';
            }
        }
        if (r->rdx == 0) {
            *out = (int64_t)g_locale_buf;
            return 1;
        }
        char loc[16];
        if (guest_copy_in_str(r->rdx, loc, sizeof(loc)) !=
            0) {
            *out = 0;
            return 1;
        }
        *out = (loc[0] == '\0' || strcmp(loc, "C") == 0 ||
                strcmp(loc, "POSIX") == 0)
                   ? (int64_t)g_locale_buf
                   : 0;
        return 1;
    }
    if (strcmp(fn, "mbstowcs") == 0) {
        size_t sl = guest_strlen(r->rdx, 16384);
        if (sl >= 16384) {
            *out = -1;
            return 1;
        }
        static uint16_t ob[8192];
        const uint8_t *s =
            (const uint8_t *)(uintptr_t)r->rdx;
        size_t on = 0, off = 0;
        while (off < sl) {
            size_t u = 0;
            uint32_t cp = crt_mb_next(932, s + off, sl - off,
                                      &u);
            if (u == 0) {
                break;
            }
            off += u;
            if (on + 2 >= 8192) {
                break;
            }
            on += utf16_encode(cp, ob + on);
        }
        if (r->rcx == 0) {
            *out = (int64_t)on;
            return 1;
        }
        size_t n = (size_t)r->r8;
        size_t put = (on < n) ? on : n;
        if (!compat_ptr_ok(r->rcx, put * 2)) {
            *out = -1;
            return 1;
        }
        memcpy((void *)(uintptr_t)r->rcx, ob, put * 2);
        *out = (int64_t)put;
        return 1;
    }
    if (strcmp(fn, "wcstombs") == 0) {
        static uint8_t ob[16384];
        if (!compat_ptr_ok(r->rdx, 2)) {
            *out = -1;
            return 1;
        }
        const uint16_t *w =
            (const uint16_t *)(uintptr_t)r->rdx;
        size_t on = 0, wi = 0;
        while (wi < 8191) {
            if (!compat_ptr_ok(r->rdx + wi * 2, 2)) {
                break;
            }
            size_t u = 0;
            uint32_t cp = utf16_next(w + wi, 8191 - wi, &u);
            if (u == 0 || cp == 0) {
                break;
            }
            wi += u;
            int rep = 0;
            if (on + 4 >= sizeof(ob)) {
                break;
            }
            on += crt_mb_encode(cp, 932, ob + on, &rep);
        }
        if (r->rcx == 0) {
            *out = (int64_t)on;
            return 1;
        }
        size_t n = (size_t)r->r8;
        size_t put = (on < n) ? on : n;
        if (!compat_ptr_ok(r->rcx, put)) {
            *out = -1;
            return 1;
        }
        memcpy((void *)(uintptr_t)r->rcx, ob, put);
        *out = (int64_t)put;
        return 1;
    }
    if (strcmp(fn, "mbtowc") == 0) {
        if (r->rdx == 0) {
            *out = 0;
            return 1;
        }
        if (!compat_ptr_ok(r->rdx, 1)) {
            *out = -1;
            return 1;
        }
        size_t max = (size_t)r->r9;
        if (max == 0) {
            max = 4;
        }
        size_t avail = guest_strlen(r->rdx, max);
        if (avail == 0) {
            if (r->rcx != 0 && compat_ptr_ok(r->rcx, 2)) {
                *(uint16_t *)(uintptr_t)r->rcx = 0;
            }
            *out = 0;
            return 1;
        }
        size_t u = 0;
        uint32_t cp = crt_mb_next(
            932, (const uint8_t *)(uintptr_t)r->rdx, avail,
            &u);
        if (r->rcx != 0 && compat_ptr_ok(r->rcx, 4)) {
            uint16_t enc[2];
            size_t en = utf16_encode(cp, enc);
            memcpy((void *)(uintptr_t)r->rcx, enc, en * 2);
        }
        *out = (int64_t)u;
        return 1;
    }
    if (strcmp(fn, "wctomb") == 0) {
        uint32_t cp = (uint32_t)r->rdx;
        uint8_t enc[4];
        size_t en;
        if (cp < 0x80) {
            enc[0] = (uint8_t)cp;
            en = 1;
        } else {
            en = sjis_encode(cp, enc);
            if (en == 0) {
                *out = -1;
                return 1;
            }
        }
        if (r->rcx != 0) {
            if (!compat_ptr_ok(r->rcx, en)) {
                *out = -1;
                return 1;
            }
            memcpy((void *)(uintptr_t)r->rcx, enc, en);
        }
        *out = (int64_t)en;
        return 1;
    }
    if (strcmp(fn, "_getpid") == 0) {
        *out = 1;
        return 1;
    }
    /* ---- KERNEL32 補完 (段階 C2) ---- */
    if (strcmp(fn, "GetSystemTimeAsFileTime") == 0) {
        if (!compat_ptr_ok(r->rcx, 8)) {
            g_last_error = 998;
            *out = 0;
            return 1;
        }
        uint64_t t = (g_pe_io.unix_time != NULL)
                         ? g_pe_io.unix_time()
                         : 0;
        uint64_t ft = (t + 11644473600ULL) * 10000000ULL;
        *(uint64_t *)(uintptr_t)r->rcx = ft;
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "QueryPerformanceCounter") == 0) {
        if (!compat_ptr_ok(r->rcx, 8)) {
            *out = 0;
            return 1;
        }
        uint64_t ms = (g_pe_io.tick_ms != NULL)
                          ? g_pe_io.tick_ms()
                          : 0;
        *(uint64_t *)(uintptr_t)r->rcx = ms * 10000ULL;
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "QueryPerformanceFrequency") == 0) {
        if (!compat_ptr_ok(r->rcx, 8)) {
            *out = 0;
            return 1;
        }
        *(uint64_t *)(uintptr_t)r->rcx = 10000000ULL;
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "GetFileType") == 0) {
        if (r->rcx <= 2) {
            *out = 2; /* FILE_TYPE_CHAR */
            return 1;
        }
        pe_file *f = pe_file_of(r->rcx);
        if (f == NULL) {
            g_last_error = 6;
            *out = 0; /* FILE_TYPE_UNKNOWN */
            return 1;
        }
        *out = 1; /* FILE_TYPE_DISK */
        return 1;
    }
    if (strcmp(fn, "GetModuleHandleExA") == 0) {
        if (!compat_ptr_ok(r->r8, 8)) {
            *out = 0;
            return 1;
        }
        if ((uint32_t)r->rcx != 0 || r->rdx != 0) {
            /* 名前指定は実行イメージ自身とホスト DLL
             * (段階 C3) のみ一致 */
            if (r->rdx != 0) {
                char name[256];
                if (guest_copy_in_str(r->rdx, name,
                                      sizeof(name)) == 0) {
                    if (g_pe_io.image_name != NULL &&
                        strcmp(name, g_pe_io.image_name) ==
                            0) {
                        *(uint64_t *)(uintptr_t)r->r8 =
                            (g_pe != NULL)
                                ? g_pe->image_base
                                : 0;
                        *out = 1;
                        return 1;
                    }
                    uint32_t cat = 0;
                    int kind = hostmod_lookup(name, &cat);
                    if (kind != PE_DLL_NONE) {
                        *(uint64_t *)(uintptr_t)r->r8 =
                            hostmod_handle(kind, cat);
                        *out = 1;
                        return 1;
                    }
                }
            }
            g_last_error = 126;
            *out = 0;
            return 1;
        }
        *(uint64_t *)(uintptr_t)r->r8 =
            (g_pe != NULL) ? g_pe->image_base : 0;
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "EncodePointer") == 0 ||
        strcmp(fn, "DecodePointer") == 0) {
        *out = (int64_t)r->rcx; /* 恒等 (文書化済み) */
        return 1;
    }
    if (strcmp(fn, "WideCharToMultiByte") == 0) {
        uint64_t dst = stack_arg(r, 5);
        int32_t dcap = (int32_t)stack_arg(r, 6);
        uint64_t usedp = stack_arg(r, 8);
        int64_t res = crt_wide_to_mb((uint32_t)r->rcx,
                                     r->r8, (int32_t)r->r9,
                                     dst, dcap);
        if (usedp != 0 && compat_ptr_ok(usedp, 4)) {
            *(int32_t *)(uintptr_t)usedp =
                g_w2mb_used_default;
        }
        *out = res;
        return 1;
    }
    if (strcmp(fn, "MultiByteToWideChar") == 0) {
        uint64_t dst = stack_arg(r, 5);
        int32_t wcap = (int32_t)stack_arg(r, 6);
        *out = crt_mb_to_wide((uint32_t)r->rcx, r->r8,
                              (int32_t)r->r9, dst, wcap);
        return 1;
    }
    if (strcmp(fn, "GetACP") == 0) {
        *out = 932;
        return 1;
    }
    if (strcmp(fn, "GetCommandLineW") == 0) {
        if (g_cmdline_w_va == 0) {
            const char *a = "";
            if (g_pe_io.cmdline_va != 0) {
                a = (const char *)(uintptr_t)
                    g_pe_io.cmdline_va;
            }
            size_t al = strlen(a);
            uint64_t buf = heap_alloc((al + 1) * 2);
            if (buf != 0) {
                uint16_t *w = (uint16_t *)(uintptr_t)buf;
                size_t off = 0, wn = 0;
                while (off < al) {
                    size_t u = 0;
                    uint32_t cp = crt_mb_next(
                        932, (const uint8_t *)a + off,
                        al - off, &u);
                    if (u == 0) {
                        break;
                    }
                    off += u;
                    wn += utf16_encode(cp, w + wn);
                }
                w[wn] = 0;
                g_cmdline_w_va = buf;
            }
        }
        *out = (int64_t)g_cmdline_w_va;
        return 1;
    }
    if (strcmp(fn, "GetEnvironmentVariableW") == 0) {
        char name[32];
        if (crt_read_wstr(r->rcx, name, sizeof(name)) != 0) {
            g_last_error = 123;
            *out = 0;
            return 1;
        }
        *out = 0;
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (g_pe_env[i].used &&
                strcmp(g_pe_env[i].name, name) == 0) {
                int64_t res = crt_write_wstr(
                    r->rdx, (uint32_t)r->r8,
                    g_pe_env[i].value);
                if (res != 0) {
                    /* 成功時は NUL を除いた長さを返す */
                    *out = res - 1;
                    return 1;
                }
                /* バッファ不足: 必要な文字数 (NUL 込み)
                 * を変換して数える */
                uint16_t tmp[128];
                const char *v = g_pe_env[i].value;
                size_t vl = strlen(v), off = 0, wn = 0;
                while (off < vl && wn < 127) {
                    size_t u = 0;
                    uint32_t cp = crt_mb_next(
                        932, (const uint8_t *)v + off,
                        vl - off, &u);
                    if (u == 0) {
                        break;
                    }
                    off += u;
                    wn += utf16_encode(cp, tmp + wn);
                }
                *out = (int64_t)(wn + 1);
                return 1;
            }
        }
        g_last_error = 203; /* ERROR_ENVVAR_NOT_FOUND */
        return 1;
    }
    if (strcmp(fn, "GetModuleFileNameW") == 0) {
        const char *name =
            (g_pe_io.image_name != NULL) ? g_pe_io.image_name
                                         : "";
        uint32_t size = (uint32_t)r->r8;
        if (size == 0 || r->rdx == 0) {
            *out = 0;
            return 1;
        }
        uint16_t tmp[256];
        size_t nl = strlen(name), off = 0, wn = 0;
        while (off < nl && wn < 255) {
            size_t u = 0;
            uint32_t cp = crt_mb_next(
                932, (const uint8_t *)name + off, nl - off,
                &u);
            if (u == 0) {
                break;
            }
            off += u;
            wn += utf16_encode(cp, tmp + wn);
        }
        size_t put = (wn < size - 1) ? wn : size - 1;
        if (!compat_ptr_ok(r->rdx, (put + 1) * 2)) {
            *out = 0;
            return 1;
        }
        memcpy((void *)(uintptr_t)r->rdx, tmp, put * 2);
        ((uint16_t *)(uintptr_t)r->rdx)[put] = 0;
        if (wn + 1 > size) {
            g_last_error = 122;
        }
        *out = (int64_t)put;
        return 1;
    }
    if (strcmp(fn, "GetCurrentDirectoryW") == 0) {
        uint32_t cap = (uint32_t)r->rcx;
        if (cap == 0 || r->rdx == 0) {
            /* 必要な文字数 (概算ではなく変換して数える) */
            uint16_t tmp[128];
            size_t nl = strlen(g_pe_cwd), off = 0, wn = 0;
            while (off < nl && wn < 127) {
                size_t u = 0;
                uint32_t cp = crt_mb_next(
                    932, (const uint8_t *)g_pe_cwd + off,
                    nl - off, &u);
                if (u == 0) {
                    break;
                }
                off += u;
                wn += utf16_encode(cp, tmp + wn);
            }
            *out = (int64_t)(wn + 1);
            return 1;
        }
        int64_t res = crt_write_wstr(r->rdx, cap, g_pe_cwd);
        *out = (res != 0) ? res - 1 : 0;
        return 1;
    }
    if (strcmp(fn, "CreateFileW") == 0) {
        char name[256];
        if (crt_read_wstr(r->rcx, name, sizeof(name)) != 0) {
            g_last_error = 123;
            *out = -1;
            return 1;
        }
        if (pe_path_protected(name)) {
            g_last_error = 5;
            *out = -1;
            return 1;
        }
        *out = win_create_file_impl(
            name, (uint32_t)r->rdx,
            (uint32_t)stack_arg(r, 5));
        return 1;
    }
    /* ---- 実バイナリの起動列が要求する追加分 ---- */
    if (strcmp(fn, "_stricmp") == 0 ||
        strcmp(fn, "_strnicmp") == 0) {
        size_t cap = (fn[4] == 'n') ? (size_t)r->r8 : 1048576;
        const uint8_t *a =
            (const uint8_t *)(uintptr_t)r->rcx;
        const uint8_t *b =
            (const uint8_t *)(uintptr_t)r->rdx;
        if (!compat_ptr_ok(r->rcx, 1) ||
            !compat_ptr_ok(r->rdx, 1)) {
            *out = 0;
            return 1;
        }
        size_t i = 0;
        int res = 0;
        while (i < cap) {
            if (!compat_ptr_ok(r->rcx + i, 1) ||
                !compat_ptr_ok(r->rdx + i, 1)) {
                break;
            }
            int ca = a[i], cb = b[i];
            if (ca >= 'A' && ca <= 'Z') {
                ca += 'a' - 'A';
            }
            if (cb >= 'A' && cb <= 'Z') {
                cb += 'a' - 'A';
            }
            if (ca != cb || ca == 0) {
                res = ca - cb;
                break;
            }
            i++;
        }
        *out = res;
        return 1;
    }
    if (strcmp(fn, "GetOEMCP") == 0) {
        *out = 932;
        return 1;
    }
    if (strcmp(fn, "wcslen") == 0) {
        if (!compat_ptr_ok(r->rcx, 2)) {
            *out = 0;
            return 1;
        }
        const uint16_t *w =
            (const uint16_t *)(uintptr_t)r->rcx;
        size_t n = 0;
        while (n < 1048576 &&
               compat_ptr_ok(r->rcx + n * 2, 2) &&
               w[n] != 0) {
            n++;
        }
        *out = (int64_t)n;
        return 1;
    }
    if (strcmp(fn, "InitializeCriticalSection") == 0) {
        if (!compat_ptr_ok(r->rcx, 40)) {
            *out = 0;
            return 1;
        }
        uint8_t *cs = (uint8_t *)(uintptr_t)r->rcx;
        memset(cs, 0, 40);
        *(int32_t *)(cs + 8) = -1; /* LockCount */
        /* 段階 C4: ホスト側の所有表にも登録する。 */
        pe_cs_ent *e = cs_find_or_create(r->rcx);
        if (e != NULL) {
            e->owner = -1;
            e->recursion = 0;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "EnterCriticalSection") == 0) {
        if (!compat_ptr_ok(r->rcx, 40)) {
            *out = 0;
            return 1;
        }
        /* 段階 C4 の実意味論: 空きなら取得、自分のもの
         * なら再入、他スレッドのものなら待ちに入る。 */
        pe_cs_ent *e = cs_find_or_create(r->rcx);
        if (e == NULL) {
            /* 所有表が満杯のときだけ旧来の帳簿更新に
             * 倒す (表は 32 件あり通常は起きない)。 */
            uint8_t *cs = (uint8_t *)(uintptr_t)r->rcx;
            *(int32_t *)(cs + 8) += 1;
            *(int32_t *)(cs + 12) += 1;
            *(uint64_t *)(cs + 16) =
                (uint64_t)thr_tid(g_thread_cur);
            *out = 0;
            return 1;
        }
        if (e->owner == -1) {
            e->owner = g_thread_cur;
            e->recursion = 1;
            cs_write_guest(r->rcx, e);
            *out = 0;
            return 1;
        }
        if (e->owner == g_thread_cur) {
            e->recursion++;
            cs_write_guest(r->rcx, e);
            *out = 0;
            return 1;
        }
        pe_thread *t = &g_threads[g_thread_cur];
        t->wait_kind = WAITK_CS;
        t->wait_cs = r->rcx;
        t->has_deadline = 0;
        t->state = THR_BLOCKED;
        thread_request_switch();
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "TryEnterCriticalSection") == 0) {
        if (!compat_ptr_ok(r->rcx, 40)) {
            *out = 0;
            return 1;
        }
        /* 段階 C5: 待たない取得試行 (静的リンクの
         * C++ ランタイムが要求する)。 */
        pe_cs_ent *e = cs_find_or_create(r->rcx);
        if (e == NULL) {
            uint8_t *cs = (uint8_t *)(uintptr_t)r->rcx;
            *(int32_t *)(cs + 8) += 1;
            *(int32_t *)(cs + 12) += 1;
            *(uint64_t *)(cs + 16) =
                (uint64_t)thr_tid(g_thread_cur);
            *out = 1;
            return 1;
        }
        if (e->owner == -1) {
            e->owner = g_thread_cur;
            e->recursion = 1;
            cs_write_guest(r->rcx, e);
            *out = 1;
            return 1;
        }
        if (e->owner == g_thread_cur) {
            e->recursion++;
            cs_write_guest(r->rcx, e);
            *out = 1;
            return 1;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "LeaveCriticalSection") == 0) {
        if (!compat_ptr_ok(r->rcx, 40)) {
            *out = 0;
            return 1;
        }
        pe_cs_ent *e = cs_find(r->rcx);
        if (e == NULL) {
            /* 所有表に無い CS はゲスト側の帳簿だけを
             * 旧来どおりに倒す。 */
            uint8_t *cs = (uint8_t *)(uintptr_t)r->rcx;
            if (*(int32_t *)(cs + 12) > 0) {
                *(int32_t *)(cs + 12) -= 1;
                *(int32_t *)(cs + 8) -= 1;
                if (*(int32_t *)(cs + 12) == 0) {
                    *(uint64_t *)(cs + 16) = 0;
                }
            }
            *out = 0;
            return 1;
        }
        /* 所有していないスレッドの Leave は無効
         * (戻り値が void なので可視の失敗にはできない)。 */
        if (e->owner == g_thread_cur && e->recursion > 0) {
            e->recursion--;
            if (e->recursion == 0) {
                e->owner = -1;
            }
            cs_write_guest(r->rcx, e);
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "DeleteCriticalSection") == 0) {
        pe_cs_ent *e = cs_find(r->rcx);
        if (e != NULL) {
            e->used = 0;
        }
        if (compat_ptr_ok(r->rcx, 40)) {
            memset((void *)(uintptr_t)r->rcx, 0, 40);
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "IsDBCSLeadByteEx") == 0) {
        uint32_t cp = (uint32_t)r->rcx;
        uint32_t b = (uint32_t)r->rdx & 0xFF;
        *out = 0;
        if (cp == 932 || cp == 0) {
            if ((b >= 0x81 && b <= 0x9F) ||
                (b >= 0xE0 && b <= 0xFC)) {
                *out = 1;
            }
        }
        return 1;
    }
    if (strcmp(fn, "SetUnhandledExceptionFilter") == 0) {
        uint64_t old = g_ue_filter;
        g_ue_filter = r->rcx;
        *out = (int64_t)old;
        return 1;
    }
    if (strcmp(fn, "TlsAlloc") == 0) {
        *out = -1; /* TLS_OUT_OF_INDEXES */
        for (int i = 0; i < 64; i++) {
            if ((g_tls_used & (1ULL << i)) == 0) {
                g_tls_used |= (1ULL << i);
                /* 全スレッド分の値を初期化する。 */
                for (int s = 0; s < PE_MAX_THREADS; s++) {
                    g_tls_values[s][i] = 0;
                }
                *out = i;
                break;
            }
        }
        if (*out < 0) {
            g_last_error = 8;
        }
        return 1;
    }
    if (strcmp(fn, "TlsFree") == 0) {
        uint32_t idx = (uint32_t)r->rcx;
        if (idx >= 64 ||
            (g_tls_used & (1ULL << idx)) == 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        g_tls_used &= ~(1ULL << idx);
        for (int s = 0; s < PE_MAX_THREADS; s++) {
            g_tls_values[s][idx] = 0;
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "TlsGetValue") == 0) {
        uint32_t idx = (uint32_t)r->rcx;
        if (idx >= 64 ||
            (g_tls_used & (1ULL << idx)) == 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        g_last_error = 0;
        /* 段階 C4: 値は実行中スレッドの行を読む。 */
        *out = (int64_t)g_tls_values[g_thread_cur][idx];
        return 1;
    }
    if (strcmp(fn, "TlsSetValue") == 0) {
        uint32_t idx = (uint32_t)r->rcx;
        if (idx >= 64 ||
            (g_tls_used & (1ULL << idx)) == 0) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        g_tls_values[g_thread_cur][idx] = r->rdx;
        *out = 1;
        return 1;
    }
    /* 段階 C4: CRT のスレッド入口。_beginthreadex は
     * CreateThread と同じ作成処理を通り、thrdaddr には
     * ハンドルではなくスレッド ID を書く。_endthread 系
     * は ExitThread と同じ終了処理。 */
    if (strcmp(fn, "_beginthreadex") == 0) {
        uint32_t initflag = (uint32_t)stack_arg(r, 5);
        uint64_t addr_ptr = stack_arg(r, 6);
        uint32_t tid = 0;
        uint64_t h = thread_create(r->r8, r->r9,
                                   (initflag & 4u) != 0, 1,
                                   &tid);
        if (h == 0) {
            crt_set_errno(12); /* ENOMEM */
            *out = 0;
            return 1;
        }
        if (addr_ptr != 0) {
            guest_write_u32(addr_ptr, tid);
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "_beginthread") == 0) {
        uint32_t tid = 0;
        uint64_t h = thread_create(r->rcx, r->r8, 0, 1,
                                   &tid);
        if (h == 0) {
            crt_set_errno(12); /* ENOMEM */
        }
        *out = (int64_t)h;
        return 1;
    }
    if (strcmp(fn, "_endthreadex") == 0 ||
        strcmp(fn, "_endthread") == 0) {
        thread_exit_current((uint32_t)r->rcx);
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "VirtualProtect") == 0) {
        /* ゲストページの保護は一様 (読み書き実行可)。
         * 範囲がイメージかヒープ内なら、旧保護として
         * その一様な値を返して成功する (pe.h に明記)。 */
        uint64_t base = (g_pe != NULL) ? g_pe->image_base
                                       : 0;
        uint64_t heap = crtdata_va();
        int in_img = g_pe != NULL && r->rcx >= base &&
                     r->rcx < base + g_pe->size_of_image;
        int in_heap = heap != 0 &&
                      r->rcx >= heap + PE_CRT_DATA_SIZE &&
                      r->rcx < heap + PE_CRT_DATA_SIZE +
                                   PE_HEAP_SIZE;
        if (!in_img && !in_heap) {
            g_last_error = 87;
            *out = 0;
            return 1;
        }
        if (r->r9 != 0 && compat_ptr_ok(r->r9, 4)) {
            *(uint32_t *)(uintptr_t)r->r9 = 0x40;
        }
        *out = 1;
        return 1;
    }
    if (strcmp(fn, "VirtualQuery") == 0) {
        /* MEMORY_BASIC_INFORMATION (48 バイト) を、
         * イメージとヒープの範囲について埋める。 */
        if (!compat_ptr_ok(r->rdx, 48)) {
            *out = 0;
            return 1;
        }
        uint64_t base = (g_pe != NULL) ? g_pe->image_base
                                       : 0;
        uint64_t heap = crtdata_va();
        uint64_t region_base = 0, region_size = 0;
        if (g_pe != NULL && r->rcx >= base &&
            r->rcx < base + g_pe->size_of_image) {
            region_base = base;
            region_size = g_pe->size_of_image;
        } else if (heap != 0 &&
                   r->rcx >= heap + PE_CRT_DATA_SIZE &&
                   r->rcx < heap + PE_CRT_DATA_SIZE +
                                PE_HEAP_SIZE) {
            region_base = heap + PE_CRT_DATA_SIZE;
            region_size = PE_HEAP_SIZE;
        } else {
            *out = 0;
            return 1;
        }
        uint8_t *mbi = (uint8_t *)(uintptr_t)r->rdx;
        memset(mbi, 0, 48);
        *(uint64_t *)(mbi + 0) = r->rcx & ~0xFFFULL;
        *(uint64_t *)(mbi + 8) = region_base;
        *(uint32_t *)(mbi + 16) = 0x40;
        *(uint64_t *)(mbi + 24) =
            region_size - ((r->rcx & ~0xFFFULL) - region_base);
        *(uint32_t *)(mbi + 32) = 0x1000; /* MEM_COMMIT */
        *(uint32_t *)(mbi + 36) = 0x40;
        *(uint32_t *)(mbi + 40) = 0x20000; /* MEM_PRIVATE */
        *out = 48;
        return 1;
    }
    if (strcmp(fn, "__C_specific_handler") == 0) {
        /* 段階 C5 で実配送に接続した (seh_c_specific_
         * handler)。旧スタブは戻り値 0 を「継続探索」
         * と称していたが、0 は実際は処理継続
         * (ExceptionContinueExecution) で、配送が
         * 無かったため露見しなかった誤りだった。 */
        return seh_c_specific_handler(r, out);
    }
    if (strcmp(fn, "__security_check_cookie") == 0) {
        /* 引数のクッキーと __security_cookie 実体を
         * 照合する。一致すればそのまま戻る。不一致は
         * 実物では fastfail で即死するので、この層
         * でもゲストを終了させる (状態コード
         * 0xC0000409 相当)。 */
        uint64_t cd = crtdata_va();
        uint64_t want = (cd != 0)
                            ? *(const uint64_t *)(uintptr_t)(
                                  cd + PE_CRT_OFF_SECCOOKIE)
                            : 0;
        if (cd == 0 || r->rcx != want) {
            compat_exit_pending = 1;
            compat_exit_code = (int)0x40000409;
        }
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "___lc_codepage_func") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_LCCP)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "___mb_cur_max_func") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0)
                   ? (int64_t)(cd + PE_CRT_OFF_MBCURMAX)
                   : 0;
        return 1;
    }
    if (strcmp(fn, "__iob_func") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_IOB)
                         : 0;
        return 1;
    }
    if (strcmp(fn, "__set_app_type") == 0 ||
        strcmp(fn, "_set_app_type") == 0) {
        /* _set_app_type は UCRT 側の名前 (段階 C3)。 */
        g_app_type = (int)r->rcx;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_amsg_exit") == 0) {
        char buf[40];
        const char *pre = "runtime error R";
        size_t l = strlen(pre);
        memcpy(buf, pre, l);
        crt_dec(buf + l, (int)r->rcx, 0, '0');
        write_out(buf, strlen(buf));
        write_out("\n", 1);
        compat_exit_pending = 1;
        compat_exit_code = 255;
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_lock") == 0 || strcmp(fn, "_unlock") == 0) {
        /* 単一スレッドではロックは競合しない (実意味論
         * として何もしないのが正しい)。 */
        *out = 0;
        return 1;
    }
    if (strcmp(fn, "_onexit") == 0) {
        if (r->rcx == 0 || !compat_ptr_ok(r->rcx, 1) ||
            g_atexit_len >= PE_ATEXIT_MAX) {
            *out = 0;
            return 1;
        }
        g_atexit[g_atexit_len++] = r->rcx;
        *out = (int64_t)r->rcx;
        return 1;
    }
    if (strcmp(fn, "localeconv") == 0) {
        uint64_t cd = crtdata_va();
        *out = (cd != 0) ? (int64_t)(cd + PE_CRT_OFF_LCONV)
                         : 0;
        return 1;
    }
    return 0;
}

/* ================================================================
 * DLL サービス (段階 C5)
 *
 * LoadLibrary の実読み込みと DllMain の呼び出しを
 * ランナーと受け渡す状態機械。op は次の 4 つ:
 *   DS_OP_LOAD: 未登録 DLL の読み込み + ATTACH
 *   DS_OP_ATTACH: 取り消し済み DLL の再 ATTACH
 *   DS_OP_DETACH: FreeLibrary で参照数が 0 → DETACH
 *   DS_OP_DETACH_ALL: プロセス終了時の逆順 DETACH
 * 呼び出し列は (TLS コールバック列 → DllMain) で、
 * 1 呼び出しごとに PE_GUI_Y_DLLSVC の保留を立て直し、
 * 戻りは pe_wndproc_returned の g_dllsvc_inflight
 * 経路で受ける。完了したら PE_GUI_Y_RET +
 * g_final_result で止まっていた文脈へ結果を返す
 * (DETACH_ALL だけは文脈が無いので保留を消す)。
 * ================================================================ */
#define DS_OP_NONE 0
#define DS_OP_LOAD 1
#define DS_OP_ATTACH 2
#define DS_OP_DETACH 3
#define DS_OP_DETACH_ALL 4
#define DS_PH_LOAD 0   /* ランナーの読み込み待ち */
#define DS_PH_TLSCB 1  /* TLS コールバック列 */
#define DS_PH_MAIN 2   /* DllMain */
#define DS_PH_NEXT 3   /* DETACH_ALL の次モジュール */

static struct {
    int active;
    int op;
    int phase;
    char name[PE_DLL_NAME_LEN];
    int modidx;
    int cbidx;
    int reason; /* 1 = ATTACH、0 = DETACH */
    uint64_t result;
    int cursor; /* DETACH_ALL 用 */
    int no_main; /* DllMain の無いモジュールだった */
} g_ds;

void pe_dllsvc_reset(void) {
    memset(&g_ds, 0, sizeof(g_ds));
    g_dllsvc_inflight = 0;
}

int pe_dllsvc_active(void) { return g_ds.active; }

static void dllsvc_yield(void) {
    g_yield = PE_GUI_Y_DLLSVC;
    gui_yield_pending = 1;
}

/* サービス完了: 止まっていた文脈へ結果を返す。 */
static int64_t dllsvc_finish(uint64_t result) {
    g_ds.active = 0;
    g_ds.op = DS_OP_NONE;
    g_ds.result = result;
    g_final_result = result;
    g_yield = PE_GUI_Y_RET;
    gui_yield_pending = 1;
    return 0;
}

/* 現在モジュールの呼び出し列を 1 つ進める。呼ぶ物が
 * 無ければ完了処理へ。poll からも戻り際からも使う。 */
static int dllsvc_step(uint64_t *fn, uint64_t args[4]) {
    const pe_module *m = pe_module_at(g_ds.modidx);
    if (m == NULL) {
        return PE_DLLSVC_DONE;
    }
    if (g_ds.phase == DS_PH_TLSCB) {
        while (g_ds.cbidx < m->desc.tls_callback_count) {
            uint64_t rva = m->desc.tls_callbacks[g_ds.cbidx++];
            if (rva == 0) {
                continue;
            }
            *fn = m->base + rva;
            args[0] = m->base;
            args[1] = (uint64_t)g_ds.reason;
            args[2] = 0;
            args[3] = 0;
            return PE_DLLSVC_CALL;
        }
        g_ds.phase = DS_PH_MAIN;
    }
    if (g_ds.phase == DS_PH_MAIN) {
        g_ds.phase = DS_PH_NEXT;
        if (m->desc.entry_rva != 0) {
            *fn = m->base + m->desc.entry_rva;
            args[0] = m->base;
            args[1] = (uint64_t)g_ds.reason;
            args[2] = 0;
            args[3] = 0;
            return PE_DLLSVC_CALL;
        }
        g_ds.no_main = 1;
    }
    return PE_DLLSVC_DONE;
}

int pe_dllsvc_poll(uint64_t *fn, uint64_t args[4]) {
    if (!g_ds.active) {
        return PE_DLLSVC_NONE;
    }
    if (g_ds.phase == DS_PH_LOAD) {
        return PE_DLLSVC_LOAD;
    }
    if (g_ds.op == DS_OP_DETACH_ALL &&
        g_ds.phase == DS_PH_NEXT) {
        /* 次の未取り消し DLL へ進む (逆順)。 */
        while (g_ds.cursor >= 1) {
            int idx = g_ds.cursor--;
            const pe_module *m = pe_module_at(idx);
            if (m != NULL && !m->is_exe && !m->detached) {
                g_ds.modidx = idx;
                g_ds.cbidx = 0;
                g_ds.phase = DS_PH_MAIN;
                g_ds.reason = 0;
                return dllsvc_step(fn, args);
            }
        }
        g_ds.active = 0;
        g_ds.op = DS_OP_NONE;
        return PE_DLLSVC_DONE;
    }
    int step = dllsvc_step(fn, args);
    if (step == PE_DLLSVC_CALL) {
        g_dllsvc_inflight = 1;
        g_dllsvc_call_len_mark = g_call_len;
    }
    if (step == PE_DLLSVC_DONE && g_ds.no_main) {
        /* DllMain の無いモジュール: 呼び出し無しで
         * 完了する。帳付けだけ済ませる。 */
        pe_module *m = (pe_module *)pe_module_at(g_ds.modidx);
        if (m != NULL) {
            if (g_ds.op == DS_OP_DETACH) {
                m->detached = 1;
                g_ds.result = 1;
            } else {
                m->detached = 0;
                m->refcount = 1;
                g_ds.result = m->base;
            }
        }
        g_ds.active = 0;
        g_ds.op = DS_OP_NONE;
    }
    return step;
}

void pe_dllsvc_load_name(char *out, size_t cap) {
    if (cap == 0) {
        return;
    }
    size_t n = strlen(g_ds.name);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(out, g_ds.name, n);
    out[n] = '\0';
}

void pe_dllsvc_loaded(uint64_t base) {
    if (!g_ds.active || g_ds.op != DS_OP_LOAD) {
        return;
    }
    if (base == 0) {
        g_last_error = 126;
        dllsvc_finish(0);
        return;
    }
    const pe_module *m = pe_module_by_base(base);
    if (m == NULL) {
        g_last_error = 126;
        dllsvc_finish(0);
        return;
    }
    g_ds.modidx = (int)(m - pe_module_at(0));
    g_ds.cbidx = 0;
    g_ds.reason = 1;
    g_ds.phase = DS_PH_TLSCB;
    dllsvc_yield();
}

uint64_t pe_dllsvc_result(void) { return g_ds.result; }

static int64_t dllsvc_call_returned(uint64_t result) {
    if (!g_ds.active) {
        return 0;
    }
    if (g_ds.op == DS_OP_DETACH_ALL) {
        /* 結果は捨てる。次のモジュールへ。 */
        g_ds.phase = DS_PH_NEXT;
        dllsvc_yield();
        return 0;
    }
    if (g_ds.phase == DS_PH_NEXT) {
        /* DllMain が終わった。 */
        pe_module *m = (pe_module *)pe_module_at(g_ds.modidx);
        if (m == NULL) {
            return dllsvc_finish(0);
        }
        if (g_ds.op == DS_OP_DETACH) {
            m->detached = 1;
            return dllsvc_finish(1);
        }
        /* ATTACH 系: FALSE なら取り消して失敗。 */
        if (result == 0) {
            m->detached = 1;
            m->refcount = 0;
            g_last_error = 1114; /* 初期化失敗 */
            return dllsvc_finish(0);
        }
        m->detached = 0;
        m->refcount = 1;
        return dllsvc_finish(m->base);
    }
    /* TLS コールバックの途中: 続きをランナーへ。 */
    dllsvc_yield();
    return 0;
}

/* LoadLibrary の実ファイル経路を開始する。戻り値は
 * ディスパッチの値 (保留が立っているので使われない)。 */
static int64_t dllsvc_begin_load(const char *name) {
    const pe_module *m = pe_module_by_name(name);
    if (m != NULL && !m->detached) {
        /* 読み込み済み: その場で参照数を増やして
         * 返す (保留は要らない)。 */
        ((pe_module *)m)->refcount++;
        return (int64_t)m->base;
    }
    memset(&g_ds, 0, sizeof(g_ds));
    g_ds.active = 1;
    size_t n = strlen(name);
    if (n >= sizeof(g_ds.name)) {
        n = sizeof(g_ds.name) - 1;
    }
    memcpy(g_ds.name, name, n);
    g_ds.name[n] = '\0';
    if (m != NULL) {
        /* 取り消し済みの再読み込み: 配置はそのまま、
         * ATTACH だけやり直す。 */
        g_ds.op = DS_OP_ATTACH;
        g_ds.modidx = (int)(m - pe_module_at(0));
        g_ds.cbidx = 0;
        g_ds.reason = 1;
        g_ds.phase = DS_PH_TLSCB;
    } else {
        g_ds.op = DS_OP_LOAD;
        g_ds.phase = DS_PH_LOAD;
        g_ds.modidx = -1;
    }
    dllsvc_yield();
    return 0;
}

static int64_t dllsvc_begin_free(uint64_t base) {
    const pe_module *mm = pe_module_by_base(base);
    if (mm == NULL || mm->is_exe) {
        g_last_error = 6;
        return 0;
    }
    pe_module *m = (pe_module *)mm;
    if (m->detached || m->refcount <= 0) {
        g_last_error = 6;
        return 0;
    }
    m->refcount--;
    if (m->refcount > 0) {
        return 1;
    }
    memset(&g_ds, 0, sizeof(g_ds));
    g_ds.active = 1;
    g_ds.op = DS_OP_DETACH;
    g_ds.modidx = (int)(m - pe_module_at(0));
    g_ds.cbidx = 0;
    g_ds.reason = 0;
    /* DETACH では TLS コールバックは DLL_THREAD_
     * DETACH の理由では呼ばない (プロセス終了時の
     * 簡略化として DllMain のみ呼ぶ)。 */
    g_ds.phase = DS_PH_MAIN;
    dllsvc_yield();
    return 0;
}

void pe_dllsvc_begin_detach_all(void) {
    if (g_ds.active) {
        return;
    }
    memset(&g_ds, 0, sizeof(g_ds));
    g_ds.active = 1;
    g_ds.op = DS_OP_DETACH_ALL;
    g_ds.phase = DS_PH_NEXT;
    g_ds.cursor = pe_module_count() - 1;
    g_ds.modidx = -1;
}

/* ================================================================
 * SEH (段階 C5): .pdata / .xdata に基づく例外配送
 *
 * 作業文脈はホスト側の配列 (gate 並び + XMM) で持ち、
 * ゲストへ渡す直前に SEH 領域 (pe_io.seh_arena_va)
 * へ CONTEXT / EXCEPTION_RECORD / DISPATCHER_
 * CONTEXT を書き出す。仮想アンワインドは UNWIND_
 * INFO のコード解釈で、.pdata の検索はモジュール
 * 登録簿のファイルバイト列に対して行う。
 * ================================================================ */

/* レジスタ番号 (UNWIND_INFO のコード用) → gate 並び
 * の添字。0=RAX 1=RCX 2=RDX 3=RBX 4=RSP 5=RBP
 * 6=RSI 7=RDI 8..15=R8..R15。 */
static const int seh_reg_gate[16] = {
    0, 1, 2, 3, 18, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14,
};
/* レジスタ番号 → CONTEXT 内オフセット。 */
static const uint32_t seh_reg_ctxoff[16] = {
    0x78, 0x80, 0x88, 0x90, 0x98, 0xA0, 0xA8, 0xB0,
    0xB8, 0xC0, 0xC8, 0xD0, 0xD8, 0xE0, 0xE8, 0xF0,
};

typedef struct {
    uint64_t r[20];    /* gate 並び */
    uint64_t xmm[32];  /* XMM0..15 (各 128 ビット) */
} seh_ctxw;

/* モジュール軽解析のキャッシュ (登録簿と並走)。 */
static pe_info g_mod_pi[PE_MAX_MODULES];
static int g_mod_pi_ok[PE_MAX_MODULES];

static const pe_info *seh_mod_pi(int idx) {
    if (idx < 0 || idx >= g_module_count) {
        return NULL;
    }
    if (!g_mod_pi_ok[idx]) {
        const pe_module *m = &g_modules[idx];
        if (pe_parse(m->data, m->len, &g_mod_pi[idx]) != 0) {
            return NULL;
        }
        g_mod_pi_ok[idx] = 1;
    }
    return &g_mod_pi[idx];
}

/* PC を含むモジュールの添字 (-1 = 無い)。 */
static int seh_module_of(uint64_t pc) {
    for (int i = 0; i < g_module_count; i++) {
        const pe_module *m = &g_modules[i];
        if (m->used && pc >= m->base &&
            pc < m->base + m->desc.size_of_image) {
            return i;
        }
    }
    return -1;
}

typedef struct {
    int mod;
    uint32_t begin_rva, end_rva, unwind_rva;
    uint64_t fe_va;      /* RUNTIME_FUNCTION の実 VA */
    uint64_t handler;    /* 言語ハンドラ VA (0 = 無し) */
    uint64_t hdata;      /* ハンドラデータ VA */
    uint64_t estab;      /* establisher frame */
    int has_fe;
} seh_frame_info;

/* .pdata から pc の RUNTIME_FUNCTION を引く。
 * 戻り値: 1 = 見つかった、0 = 無い (リーフ)、
 * -1 = 表が壊れている。 */
static int seh_lookup_fe(int mod, uint64_t pc,
                         seh_frame_info *fi) {
    const pe_module *m = &g_modules[mod];
    const pe_info *pi = seh_mod_pi(mod);
    if (pi == NULL || pi->pdata_rva == 0) {
        return 0;
    }
    uint32_t rva = (uint32_t)(pc - m->base);
    uint32_t count = pi->pdata_size / 12;
    uint32_t lo = 0, hi = count, best = 0xFFFFFFFFu;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        uint32_t eoff, begin;
        if (pe_rva_to_offset(pi, m->data, m->len,
                             pi->pdata_rva + mid * 12,
                             &eoff) != 0 ||
            rd32(m->data, m->len, eoff, &begin) != 0) {
            return -1;
        }
        if (begin <= rva) {
            best = mid;
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (best == 0xFFFFFFFFu) {
        return 0;
    }
    uint32_t eoff, begin, end, unwind;
    if (pe_rva_to_offset(pi, m->data, m->len,
                         pi->pdata_rva + best * 12,
                         &eoff) != 0 ||
        rd32(m->data, m->len, eoff, &begin) != 0 ||
        rd32(m->data, m->len, eoff + 4, &end) != 0 ||
        rd32(m->data, m->len, eoff + 8, &unwind) != 0) {
        return -1;
    }
    if (rva < begin || rva >= end || begin >= end) {
        return 0;
    }
    fi->mod = mod;
    fi->begin_rva = begin;
    fi->end_rva = end;
    fi->unwind_rva = unwind;
    fi->fe_va = m->base + pi->pdata_rva + best * 12;
    fi->has_fe = 1;
    return 1;
}

/* UNWIND_INFO をファイルバイト列から読む。 */
typedef struct {
    uint8_t version, flags, prolog, count, frame_reg,
        frame_off;
    uint32_t codes_off; /* ファイルオフセット */
    uint32_t handler_rva;
    uint32_t hdata_rva;
} seh_unwind_info;

static int seh_read_unwind_info(int mod, uint32_t unwind_rva,
                                seh_unwind_info *ui) {
    const pe_module *m = &g_modules[mod];
    const pe_info *pi = seh_mod_pi(mod);
    if (pi == NULL) {
        return -1;
    }
    uint32_t off;
    if (pe_rva_to_offset(pi, m->data, m->len, unwind_rva,
                         &off) != 0 ||
        off + 4 > m->len) {
        return -1;
    }
    const uint8_t *d = m->data;
    ui->version = d[off] & 7;
    ui->flags = (d[off] >> 3) & 0x1F;
    if (ui->version != 1 && ui->version != 2) {
        return -1;
    }
    ui->prolog = d[off + 1];
    ui->count = d[off + 2];
    ui->frame_reg = d[off + 3] & 0xF;
    ui->frame_off = (d[off + 3] >> 4) & 0xF;
    ui->codes_off = off + 4;
    if (ui->codes_off + (uint32_t)ui->count * 2 > m->len) {
        return -1;
    }
    ui->handler_rva = 0;
    ui->hdata_rva = 0;
    if ((ui->flags & 0x3) != 0) { /* EHANDLER / UHANDLER */
        uint32_t hoff = ui->codes_off +
                        ((ui->count + 1) & ~1u) * 2;
        if (hoff + 4 > m->len ||
            rd32(m->data, m->len, hoff,
                 &ui->handler_rva) != 0) {
            return -1;
        }
        /* ハンドラデータはハンドラ RVA の直後。 */
        ui->hdata_rva = unwind_rva + (hoff - off) + 4;
    }
    return 0;
}

/* 連鎖情報 (CHAININFO) を辿って実効の UNWIND_INFO
 * を得る。ハンドラは外側にあればそちらを優先する。 */
static int seh_read_ui_follow(int mod, uint32_t unwind_rva,
                              seh_unwind_info *ui, int depth) {
    if (seh_read_unwind_info(mod, unwind_rva, ui) != 0) {
        return -1;
    }
    if ((ui->flags & 0x4) == 0) {
        return 0;
    }
    if (depth >= 4) {
        return -1;
    }
    const pe_module *m = &g_modules[mod];
    uint32_t cu;
    if (ui->codes_off + 12 > m->len ||
        rd32(m->data, m->len, ui->codes_off + 8, &cu) != 0) {
        return -1;
    }
    int had_handler = (ui->flags & 0x3) != 0;
    uint32_t saved_handler = ui->handler_rva;
    uint32_t saved_hdata = ui->hdata_rva;
    if (seh_read_ui_follow(mod, cu, ui, depth + 1) != 0) {
        return -1;
    }
    if (had_handler) {
        ui->handler_rva = saved_handler;
        ui->hdata_rva = saved_hdata;
    }
    return 0;
}

/* ゲストスタック読み (アンワインド用)。 */
static int seh_stack_rd64(uint64_t va, uint64_t *out) {
    return od_guest_read(va, out, 8);
}

/* 1 フレーム分の仮想アンワインドを ctx に適用する。
 * fi は対象フレームの情報 (has_fe 前提)。
 * 戻り値: 0 = 成功、-1 = 壊れたコード / 範囲外。 */
static int seh_apply_unwind(seh_ctxw *ctx,
                            const seh_frame_info *fi,
                            uint64_t pc) {
    const pe_module *m = &g_modules[fi->mod];
    seh_unwind_info ui;
    if (seh_read_ui_follow(fi->mod, fi->unwind_rva, &ui,
                           0) != 0) {
        return -1;
    }
    uint64_t rsp = ctx->r[18];
    uint64_t rsp0 = rsp;
    uint32_t pc_off = (uint32_t)(pc - m->base) - fi->begin_rva;
    int in_prolog = pc_off < ui.prolog;
    const uint8_t *d = m->data;
    uint32_t ci = 0;
    int machframe = 0;
    while (ci < ui.count) {
        uint32_t coff = ui.codes_off + ci * 2;
        uint8_t code_off = d[coff];
        uint8_t op = d[coff + 1] & 0xF;
        uint8_t info = (d[coff + 1] >> 4) & 0xF;
        ci++;
        if (in_prolog && code_off > pc_off) {
            /* まだ実行されていないプロローグは、
             * 追加スロットだけ読み飛ばす。 */
            if (op == 1) {
                ci += (info == 0) ? 1 : 2;
            } else if (op == 4 || op == 8) {
                ci += 1;
            } else if (op == 5 || op == 9) {
                ci += 2;
            }
            continue;
        }
        switch (op) {
        case 0: /* PUSH_NONVOL */
            if (seh_stack_rd64(rsp, &ctx->r[seh_reg_gate[info]]) != 0) {
                return -1;
            }
            rsp += 8;
            break;
        case 1: /* ALLOC_LARGE */
            if (info == 0) {
                if (ci >= ui.count) {
                    return -1;
                }
                uint16_t v = (uint16_t)(d[ui.codes_off + ci * 2] |
                             (d[ui.codes_off + ci * 2 + 1] << 8));
                ci++;
                rsp += (uint64_t)v * 8;
            } else {
                if (ci + 1 >= ui.count) {
                    return -1;
                }
                uint32_t v = (uint32_t)d[ui.codes_off + ci * 2] |
                    ((uint32_t)d[ui.codes_off + ci * 2 + 1] << 8) |
                    ((uint32_t)d[ui.codes_off + (ci + 1) * 2] << 16) |
                    ((uint32_t)d[ui.codes_off + (ci + 1) * 2 + 1] << 24);
                ci += 2;
                rsp += v;
            }
            break;
        case 2: /* ALLOC_SMALL */
            rsp += (uint64_t)info * 8 + 8;
            break;
        case 3: /* SET_FPREG: 復元は不要 */
            break;
        case 4: /* SAVE_NONVOL */
        case 8: { /* SAVE_XMM128 */
            if (ci >= ui.count) {
                return -1;
            }
            uint16_t v = (uint16_t)(d[ui.codes_off + ci * 2] |
                         (d[ui.codes_off + ci * 2 + 1] << 8));
            ci++;
            uint64_t addr = rsp0 + (uint64_t)v * (op == 8 ? 16 : 8);
            if (op == 4) {
                if (seh_stack_rd64(addr, &ctx->r[seh_reg_gate[info]]) != 0) {
                    return -1;
                }
            } else {
                uint64_t lo, hi;
                if (seh_stack_rd64(addr, &lo) != 0 ||
                    seh_stack_rd64(addr + 8, &hi) != 0) {
                    return -1;
                }
                ctx->xmm[info * 2] = lo;
                ctx->xmm[info * 2 + 1] = hi;
            }
            break;
        }
        case 5: /* SAVE_NONVOL_FAR */
        case 9: { /* SAVE_XMM128_FAR */
            if (ci + 1 >= ui.count) {
                return -1;
            }
            uint32_t v = (uint32_t)d[ui.codes_off + ci * 2] |
                ((uint32_t)d[ui.codes_off + ci * 2 + 1] << 8) |
                ((uint32_t)d[ui.codes_off + (ci + 1) * 2] << 16) |
                ((uint32_t)d[ui.codes_off + (ci + 1) * 2 + 1] << 24);
            ci += 2;
            uint64_t addr = rsp0 + v;
            if (op == 5) {
                if (seh_stack_rd64(addr, &ctx->r[seh_reg_gate[info]]) != 0) {
                    return -1;
                }
            } else {
                uint64_t lo, hi;
                if (seh_stack_rd64(addr, &lo) != 0 ||
                    seh_stack_rd64(addr + 8, &hi) != 0) {
                    return -1;
                }
                ctx->xmm[info * 2] = lo;
                ctx->xmm[info * 2 + 1] = hi;
            }
            break;
        }
        case 10: { /* PUSH_MACHFRAME */
            uint64_t base = rsp + (info ? 8 : 0);
            uint64_t nrip, nrsp;
            if (seh_stack_rd64(base, &nrip) != 0 ||
                seh_stack_rd64(base + 24, &nrsp) != 0) {
                return -1;
            }
            ctx->r[15] = nrip;
            rsp = nrsp;
            machframe = 1;
            break;
        }
        default:
            return -1; /* 未対応コードは可視に失敗 */
        }
    }
    if (!machframe) {
        uint64_t ret;
        if (seh_stack_rd64(rsp, &ret) != 0) {
            return -1;
        }
        ctx->r[15] = ret;
        rsp += 8;
    }
    ctx->r[18] = rsp;
    return 0;
}

/* フレーム情報 (handler / establisher) を埋める。
 * lookup 済みの fi に対して UNWIND_INFO を読む。 */
static int seh_frame_fill(seh_frame_info *fi,
                          const seh_ctxw *ctx, uint64_t pc) {
    const pe_module *m = &g_modules[fi->mod];
    seh_unwind_info ui;
    if (seh_read_ui_follow(fi->mod, fi->unwind_rva, &ui,
                           0) != 0) {
        return -1;
    }
    fi->handler = (ui.handler_rva != 0)
                      ? m->base + ui.handler_rva
                      : 0;
    fi->hdata = (ui.handler_rva != 0)
                    ? m->base + ui.hdata_rva
                    : 0;
    if (ui.frame_reg != 0) {
        fi->estab = ctx->r[seh_reg_gate[ui.frame_reg]] -
                    (uint64_t)ui.frame_off * 16;
    } else {
        fi->estab = ctx->r[18];
    }
    (void)pc;
    return 0;
}

/* ---- SEH の配送状態機械 ---- */
#define SEH_PH_SEARCH 1
#define SEH_PH_UNWIND 2
#define EXN_CALL_LANG 1
#define EXN_CALL_FILTER 2
#define EXN_CALL_UEF 3
/* SEH 領域のレイアウト (pe_io.seh_arena_va から)。 */
#define SEH_A_EXC 0x000
#define SEH_A_CTX 0x100
#define SEH_A_DC 0x600
#define SEH_A_EP 0x680

static struct {
    int active;
    int api_origin;
    int phase;
    uint32_t code;
    uint32_t nparams;
    uint64_t params[15];
    uint64_t exc_address;
    int noncontinuable;
    seh_ctxw origin, cur;
    uint64_t walk_pc;
    seh_frame_info fi;
    uint64_t fi_pc;
    uint64_t target_estab, target_ip;
    uint64_t ret_value;
    int ret_value_set;
    uint64_t csh_estab, csh_target_ip;
    int uef_tried;
    /* 段階 C5: 言語ハンドラの中から RtlUnwindEx が
     * 呼ばれて配送を引き継いだ印と、ターゲット
     * フレームへの TARGET_UNWIND 呼び出し中か。 */
    int took_over;
    uint64_t took_over_seq;
    int target_call;
    uint64_t resume_frame[20];
} g_seh;
static int g_exn_call_kind;
static uint64_t g_exn_fn;
static uint64_t g_exn_args[4];

void pe_seh_reset(void) {
    memset(&g_seh, 0, sizeof(g_seh));
    g_exn_inflight = 0;
    g_exn_call_kind = 0;
    for (int i = 0; i < PE_MAX_MODULES; i++) {
        g_mod_pi_ok[i] = 0;
    }
}

int pe_seh_active(void) { return g_seh.active; }

static uint64_t seh_arena(void) { return g_pe_io.seh_arena_va; }

/* 作業文脈をゲスト CONTEXT へ書き出す。 */
static void seh_ctx_store(uint64_t va, const seh_ctxw *c) {
    uint8_t buf[1232];
    memset(buf, 0, sizeof(buf));
    uint32_t flags = 0x10004F; /* AMD64|CONTROL|INTEGER|
                                  SEGMENTS|FLOATING */
    memcpy(buf + 0x30, &flags, 4);
    uint32_t mxcsr = 0x1F80;
    memcpy(buf + 0x34, &mxcsr, 4);
    uint16_t cs = (uint16_t)c->r[16];
    uint16_t ss = (uint16_t)c->r[19];
    uint16_t flat = 0x3B;
    memcpy(buf + 0x38, &cs, 2);
    memcpy(buf + 0x3A, &flat, 2);
    memcpy(buf + 0x3C, &flat, 2);
    uint16_t fs = 0x53;
    memcpy(buf + 0x3E, &fs, 2);
    memcpy(buf + 0x40, &flat, 2);
    memcpy(buf + 0x42, &ss, 2);
    uint32_t efl = (uint32_t)c->r[17];
    memcpy(buf + 0x44, &efl, 4);
    for (int reg = 0; reg < 16; reg++) {
        uint64_t v = c->r[seh_reg_gate[reg]];
        memcpy(buf + seh_reg_ctxoff[reg], &v, 8);
    }
    memcpy(buf + 0xF8, &c->r[15], 8);
    for (int i = 0; i < 16; i++) {
        memcpy(buf + 0x100 + i * 16, &c->xmm[i * 2], 8);
        memcpy(buf + 0x108 + i * 16, &c->xmm[i * 2 + 1], 8);
    }
    od_guest_write(va, buf, sizeof(buf));
}

/* ゲスト CONTEXT を作業文脈へ読み戻す。 */
static void seh_ctx_load(uint64_t va, seh_ctxw *c) {
    uint8_t buf[1232];
    memset(c, 0, sizeof(*c));
    if (od_guest_read(va, buf, sizeof(buf)) != 0) {
        return;
    }
    for (int reg = 0; reg < 16; reg++) {
        uint64_t v;
        memcpy(&v, buf + seh_reg_ctxoff[reg], 8);
        c->r[seh_reg_gate[reg]] = v;
    }
    uint64_t rip;
    memcpy(&rip, buf + 0xF8, 8);
    c->r[15] = rip;
    uint16_t cs, ss;
    memcpy(&cs, buf + 0x38, 2);
    memcpy(&ss, buf + 0x42, 2);
    c->r[16] = cs;
    c->r[19] = ss;
    uint32_t efl;
    memcpy(&efl, buf + 0x44, 4);
    c->r[17] = efl;
    for (int i = 0; i < 16; i++) {
        memcpy(&c->xmm[i * 2], buf + 0x100 + i * 16, 8);
        memcpy(&c->xmm[i * 2 + 1], buf + 0x108 + i * 16, 8);
    }
}

/* EXCEPTION_RECORD を書き出す (flags は配送段階)。 */
static void seh_write_record(uint32_t flags) {
    uint8_t buf[160];
    memset(buf, 0, sizeof(buf));
    memcpy(buf + 0x00, &g_seh.code, 4);
    memcpy(buf + 0x04, &flags, 4);
    memcpy(buf + 0x10, &g_seh.exc_address, 8);
    memcpy(buf + 0x18, &g_seh.nparams, 4);
    for (int i = 0; i < 15; i++) {
        memcpy(buf + 0x20 + i * 8, &g_seh.params[i], 8);
    }
    od_guest_write(seh_arena() + SEH_A_EXC, buf, sizeof(buf));
}

/* DISPATCHER_CONTEXT を書き出す。 */
static void seh_write_dc(const seh_frame_info *fi,
                         uint64_t ctrl_pc) {
    uint8_t buf[0x50];
    memset(buf, 0, sizeof(buf));
    const pe_module *m = &g_modules[fi->mod];
    memcpy(buf + 0x00, &ctrl_pc, 8);
    memcpy(buf + 0x08, &m->base, 8);
    memcpy(buf + 0x10, &fi->fe_va, 8);
    memcpy(buf + 0x18, &fi->estab, 8);
    uint64_t ctx_va = seh_arena() + SEH_A_CTX;
    memcpy(buf + 0x28, &ctx_va, 8);
    memcpy(buf + 0x30, &fi->handler, 8);
    memcpy(buf + 0x38, &fi->hdata, 8);
    od_guest_write(seh_arena() + SEH_A_DC, buf, sizeof(buf));
}

static void seh_yield_kind(int kind) {
    g_yield = kind;
    gui_yield_pending = 1;
}

/* ゲストコードの呼び出しを 1 つ発行する。 */
static void seh_start_call(int kind, uint64_t fn,
                           uint64_t a0, uint64_t a1,
                           uint64_t a2, uint64_t a3) {
    g_exn_inflight = 1;
    g_exn_call_kind = kind;
    g_exn_call_seq++;
    g_exn_call_len_mark = g_call_len;
    g_exn_fn = fn;
    g_exn_args[0] = a0;
    g_exn_args[1] = a1;
    g_exn_args[2] = a2;
    g_exn_args[3] = a3;
    seh_yield_kind(PE_GUI_Y_EXNCALL);
}

void pe_exn_call(uint64_t *fn, uint64_t args[4],
                 int *has_frame, int *api_origin) {
    *fn = g_exn_fn;
    for (int i = 0; i < 4; i++) {
        args[i] = g_exn_args[i];
    }
    *has_frame = (g_exn_call_kind == EXN_CALL_FILTER);
    *api_origin = g_seh.api_origin;
}

void pe_seh_resume_frame(uint64_t *frame) {
    for (int i = 0; i < 20; i++) {
        frame[i] = g_seh.resume_frame[i];
    }
}

/* 配送の決着: 処理継続 (起点文脈へ戻る)。 */
static void seh_finish_continue(void) {
    g_seh.active = 0;
    if (g_seh.api_origin) {
        g_final_result = 0;
        seh_yield_kind(PE_GUI_Y_RET);
        return;
    }
    for (int i = 0; i < 20; i++) {
        g_seh.resume_frame[i] = g_seh.origin.r[i];
    }
    seh_yield_kind(PE_GUI_Y_SEHRESUME);
}

/* 配送の決着: アンワインド完了 (対象へ跳ぶ)。 */
static void seh_finish_unwind(void) {
    /* 再開文脈は、ターゲットフレームに到達した時点の
     * walk 文脈そのもの (RtlUnwindEx の意味論: ターゲット
     * フレーム自身のアンワインドは適用しない)。Rsp は
     * 内側フレームのアンワインドで計算された、ターゲット
     * フレームの呼び出し地点の値のままにする
     * (establisher を Rsp に使うと着地点のエピローグが
     * 壊れる — 段階 C5 で実測)。 */
    g_seh.cur.r[15] = g_seh.target_ip;
    if (g_seh.ret_value_set) {
        g_seh.cur.r[0] = g_seh.ret_value;
    }
    for (int i = 0; i < 20; i++) {
        g_seh.resume_frame[i] = g_seh.cur.r[i];
    }
    g_seh.active = 0;
    seh_yield_kind(PE_GUI_Y_SEHRESUME);
}

/* 配送の決着: 未処理。 */
static void seh_finish_unhandled(void) {
    if (g_ue_filter != 0 && !g_seh.uef_tried &&
        seh_arena() != 0) {
        g_seh.uef_tried = 1;
        uint64_t ep[2];
        ep[0] = seh_arena() + SEH_A_EXC;
        ep[1] = seh_arena() + SEH_A_CTX;
        seh_write_record(0);
        seh_ctx_store(ep[1], &g_seh.origin);
        od_guest_write(seh_arena() + SEH_A_EP, ep, 16);
        seh_start_call(EXN_CALL_UEF, g_ue_filter,
                       seh_arena() + SEH_A_EP, 0, 0, 0);
        return;
    }
    g_seh.active = 0;
    seh_yield_kind(PE_GUI_Y_SEHKILL);
}

/* リーフ関数の戻りアドレスを 1 つ pop する。 */
static int seh_leaf_pop(seh_ctxw *c) {
    uint64_t ret;
    if (seh_stack_rd64(c->r[18], &ret) != 0) {
        return -1;
    }
    c->r[15] = ret;
    c->r[18] += 8;
    return 0;
}

/* 状態機械を、ゲスト呼び出しが要る所か決着まで進める。 */
static void seh_advance(void) {
    int guard = 0;
    while (g_seh.active) {
        if (++guard > 8192) {
            seh_finish_unhandled();
            return;
        }
        uint64_t pc = g_seh.walk_pc;
        if (pc == 0) {
            if (g_seh.phase == SEH_PH_UNWIND &&
                g_seh.target_estab == 0) {
                /* 全段アンワインドの終わり。 */
                g_seh.active = 0;
                seh_yield_kind(PE_GUI_Y_SEHKILL);
                return;
            }
            seh_finish_unhandled();
            return;
        }
        int mod = seh_module_of(pc);
        if (mod < 0) {
            seh_finish_unhandled();
            return;
        }
        seh_frame_info fi;
        memset(&fi, 0, sizeof(fi));
        int lk = seh_lookup_fe(mod, pc, &fi);
        if (lk < 0) {
            seh_finish_unhandled();
            return;
        }
        if (lk == 0) {
            if (seh_leaf_pop(&g_seh.cur) != 0) {
                seh_finish_unhandled();
                return;
            }
            g_seh.walk_pc = g_seh.cur.r[15] != 0
                                ? g_seh.cur.r[15] - 1
                                : 0;
            continue;
        }
        if (seh_frame_fill(&fi, &g_seh.cur, pc) != 0) {
            seh_finish_unhandled();
            return;
        }
        if (g_seh.phase == SEH_PH_UNWIND &&
            fi.estab == g_seh.target_estab) {
            /* ターゲットフレーム: ハンドラがある場合は
             * TARGET_UNWIND 付きで 1 度だけ呼ぶ
             * (RtlUnwindEx の意味論。libgcc の
             * _GCC_specific_handler はこの呼び出しで
             * ContextRecord へ着地点の RDX を書く)。
             * ハンドラが無いか呼び終えたら決着。 */
            if (fi.handler != 0 && !g_seh.target_call) {
                g_seh.target_call = 1;
                g_seh.fi = fi;
                g_seh.fi_pc = pc;
                seh_write_record(0x22);
                seh_ctx_store(seh_arena() + SEH_A_CTX,
                              &g_seh.cur);
                seh_write_dc(&fi, pc);
                seh_start_call(EXN_CALL_LANG, fi.handler,
                               seh_arena() + SEH_A_EXC,
                               fi.estab,
                               seh_arena() + SEH_A_CTX,
                               seh_arena() + SEH_A_DC);
                return;
            }
            seh_finish_unwind();
            return;
        }
        g_seh.fi = fi;
        g_seh.fi_pc = pc;
        if (fi.handler != 0) {
            uint32_t flags =
                (g_seh.phase == SEH_PH_UNWIND) ? 0x2 : 0;
            seh_write_record(flags);
            /* DISPATCHER_CONTEXT.ContextRecord の意味:
             * 探索段階では例外の起点文脈、アンワインド
             * 段階では現在のフレームの文脈。 */
            seh_ctx_store(seh_arena() + SEH_A_CTX,
                          (g_seh.phase == SEH_PH_UNWIND)
                              ? &g_seh.cur
                              : &g_seh.origin);
            seh_write_dc(&fi, pc);
            seh_start_call(EXN_CALL_LANG, fi.handler,
                           seh_arena() + SEH_A_EXC, fi.estab,
                           seh_arena() + SEH_A_CTX,
                           seh_arena() + SEH_A_DC);
            return;
        }
        if (seh_apply_unwind(&g_seh.cur, &fi, pc) != 0) {
            seh_finish_unhandled();
            return;
        }
        g_seh.walk_pc = g_seh.cur.r[15] != 0
                            ? g_seh.cur.r[15] - 1
                            : 0;
    }
}

/* アンワインド段階へ入る (起点文脈からやり直す)。 */
static void seh_begin_unwind(uint64_t target_estab,
                             uint64_t target_ip) {
    g_seh.phase = SEH_PH_UNWIND;
    g_seh.target_estab = target_estab;
    g_seh.target_ip = target_ip;
    g_seh.cur = g_seh.origin;
    g_seh.walk_pc = g_seh.origin.r[15];
    seh_advance();
}

/* フィルタ / ハンドラ呼び出しの戻り。 */
static int64_t exn_call_returned(uint64_t result) {
    int kind = g_exn_call_kind;
    if (kind == EXN_CALL_UEF) {
        g_exn_call_kind = 0;
        if ((int32_t)result == 1) {
            /* EXCEPTION_EXECUTE_HANDLER: 例外コードで
             * プロセスを終わらせる。 */
            compat_exit_pending = 1;
            compat_exit_code = (int)(g_seh.code & 0x7FFFFFFF);
            g_seh.active = 0;
            seh_yield_kind(PE_GUI_Y_SEHKILL);
            return 0;
        }
        g_seh.active = 0;
        seh_yield_kind(PE_GUI_Y_SEHKILL);
        return 0;
    }
    if (kind == EXN_CALL_FILTER) {
        if ((int32_t)result == 1) {
            /* EXCEPTION_EXECUTE_HANDLER */
            g_exn_call_kind = 0;
            seh_begin_unwind(g_seh.csh_estab,
                             g_seh.csh_target_ip);
            return 0;
        }
        /* 継続探索 / 処理継続は、止まっている言語
         * ハンドラ文脈へ disposition として返す。 */
        g_exn_call_kind = EXN_CALL_LANG;
        g_exn_inflight = 1;
        g_final_result = ((int32_t)result == -1)
                             ? 0 /* ContinueExecution */
                             : 1 /* ContinueSearch */;
        seh_yield_kind(PE_GUI_Y_RET);
        return 0;
    }
    /* EXN_CALL_LANG: result は EXCEPTION_DISPOSITION。 */
    g_exn_call_kind = 0;
    if (g_seh.took_over &&
        g_exn_call_seq == g_seh.took_over_seq) {
        /* このハンドラは RtlUnwindEx を呼んで配送を
         * 引き継がせた (libgcc の personality)。
         * ハンドラ自身の戻りは配送に使わない —
         * walk が置いた保留をそのまま残す。世代が
         * 一致する戻り (引き継いだ呼び出し本人) だけ
         * が対象で、walk が後から発行した呼び出しの
         * 戻りは通常どおり処理する。 */
        g_seh.took_over = 0;
        return 0;
    }
    if (!g_seh.active) {
        return 0;
    }
    if (g_seh.target_call) {
        /* TARGET_UNWIND 呼び出しの戻り: ハンドラが
         * ContextRecord へ書いた変更 (着地点の RDX
         * など) を読み直して決着する。 */
        g_seh.target_call = 0;
        seh_ctxw nc;
        seh_ctx_load(seh_arena() + SEH_A_CTX, &nc);
        g_seh.cur = nc;
        seh_finish_unwind();
        return 0;
    }
    if (g_seh.phase == SEH_PH_UNWIND) {
        /* アンワインド通知への応答内容によらず、
         * そのフレームを巻き戻して先へ進む。 */
        if (seh_apply_unwind(&g_seh.cur, &g_seh.fi,
                             g_seh.fi_pc) != 0) {
            seh_finish_unhandled();
            return 0;
        }
        g_seh.walk_pc = g_seh.cur.r[15] != 0
                            ? g_seh.cur.r[15] - 1
                            : 0;
        seh_advance();
        return 0;
    }
    if ((int32_t)result == 0) {
        /* ExceptionContinueExecution */
        if (g_seh.noncontinuable) {
            seh_finish_unhandled();
            return 0;
        }
        seh_finish_continue();
        return 0;
    }
    if ((int32_t)result == 1) {
        /* ExceptionContinueSearch: このフレームを
         * 巻き戻して探索を続ける。 */
        if (seh_apply_unwind(&g_seh.cur, &g_seh.fi,
                             g_seh.fi_pc) != 0) {
            seh_finish_unhandled();
            return 0;
        }
        g_seh.walk_pc = g_seh.cur.r[15] != 0
                            ? g_seh.cur.r[15] - 1
                            : 0;
        seh_advance();
        return 0;
    }
    /* NestedException / CollideUnwind はこの層では
     * 未処理として終わらせる。 */
    seh_finish_unhandled();
    return 0;
}

int pe_seh_fault_begin(const pe_seh_fault *f) {
    if (g_seh.active || seh_arena() == 0 || f == NULL) {
        return -1;
    }
    memset(&g_seh, 0, sizeof(g_seh));
    uint32_t code = 0xC0000005;
    uint32_t nparams = 0;
    uint64_t info[3] = {0, 0, 0};
    switch (f->vector) {
    case 0:
        code = 0xC0000094; /* 整数ゼロ除算 */
        break;
    case 3:
        code = 0x80000003; /* ブレークポイント */
        break;
    case 4:
        code = 0xC0000095; /* 整数オーバーフロー */
        break;
    case 5:
        code = 0xC000008C; /* 配列境界 */
        break;
    case 6:
        code = 0xC000001D; /* 不正命令 */
        break;
    case 13:
        code = 0xC0000005;
        break;
    case 14:
        code = 0xC0000005;
        info[0] = (f->error_code & 0x2) ? 1 : 0;
        info[1] = f->cr2;
        nparams = 2;
        break;
    case 16:
        code = 0xC000008E; /* 浮動小数点例外 */
        break;
    case 17:
        code = 0x80000002; /* 配置ずれ */
        info[1] = f->cr2;
        nparams = 2;
        break;
    case 19:
        code = 0xC000008E;
        break;
    default:
        code = 0xC0000005;
        break;
    }
    g_seh.code = code;
    g_seh.nparams = nparams;
    g_seh.params[0] = info[0];
    g_seh.params[1] = info[1];
    g_seh.params[2] = info[2];
    memset(&g_seh.origin, 0, sizeof(g_seh.origin));
    for (int i = 0; i < 20; i++) {
        g_seh.origin.r[i] = f->regs[i];
    }
    g_seh.exc_address = f->regs[15];
    g_seh.cur = g_seh.origin;
    g_seh.walk_pc = g_seh.origin.r[15];
    g_seh.phase = SEH_PH_SEARCH;
    g_seh.active = 1;
    g_seh.api_origin = 0;
    seh_advance();
    return 0;
}

/* __C_specific_handler の実実装 (段階 C5)。
 * crt_dispatch から呼ばれる。スコープ表を引き、
 * フィルタが要れば EXN_CALL_FILTER の保留で止まる。 */
static int seh_c_specific_handler(compat_regs *r,
                                  int64_t *out) {
    uint64_t exc_va = r->rcx;
    uint64_t estab = r->rdx;
    uint64_t dc_va = r->r9;
    uint32_t flags = 0;
    uint64_t ctrl_pc = 0, image_base = 0, hdata = 0;
    if (od_guest_read(exc_va + 4, &flags, 4) != 0 ||
        od_guest_read(dc_va + 0x00, &ctrl_pc, 8) != 0 ||
        od_guest_read(dc_va + 0x08, &image_base, 8) != 0 ||
        od_guest_read(dc_va + 0x38, &hdata, 8) != 0) {
        *out = 1;
        return 1;
    }
    if ((flags & 0x6) != 0) {
        /* UNWINDING / EXIT_UNWIND: __finally はこの層
         * では呼ばない (pe.h の正直な制限)。 */
        *out = 1; /* ExceptionContinueSearch */
        return 1;
    }
    if (hdata == 0 || !g_seh.active) {
        *out = 1;
        return 1;
    }
    uint32_t count = 0;
    if (od_guest_read(hdata, &count, 4) != 0 || count > 1024) {
        *out = 1;
        return 1;
    }
    uint64_t ctrl_rva = ctrl_pc - image_base;
    for (uint32_t i = 0; i < count; i++) {
        uint32_t e[4];
        if (od_guest_read(hdata + 4 + (uint64_t)i * 16, e,
                          16) != 0) {
            *out = 1;
            return 1;
        }
        if (ctrl_rva < e[0] || ctrl_rva >= e[1]) {
            continue;
        }
        if (e[3] == 0) {
            continue; /* __finally 項は探索では飛ばす */
        }
        if (e[2] == 1) {
            /* 定数 1 のフィルタ: そのまま実行。 */
            seh_begin_unwind(estab, image_base + e[3]);
            *out = 0;
            return 1;
        }
        g_seh.csh_estab = estab;
        g_seh.csh_target_ip = image_base + e[3];
        seh_start_call(EXN_CALL_FILTER, image_base + e[2],
                       exc_va, estab, 0, 0);
        *out = 0;
        return 1;
    }
    *out = 1; /* ExceptionContinueSearch */
    return 1;
}

/* RaiseException の配送開始 (段階 C5)。 */
static int64_t seh_raise(compat_regs *r) {
    if (g_seh.active || seh_arena() == 0) {
        /* 配送中の例外は入れ子にしない。 */
        g_seh.active = 0;
        seh_yield_kind(PE_GUI_Y_SEHKILL);
        return 0;
    }
    memset(&g_seh, 0, sizeof(g_seh));
    const uint64_t *q = (const uint64_t *)r;
    for (int i = 0; i < 20; i++) {
        g_seh.origin.r[i] = q[i];
    }
    uint64_t ret = 0;
    if (seh_stack_rd64(q[18], &ret) != 0) {
        seh_yield_kind(PE_GUI_Y_SEHKILL);
        return 0;
    }
    g_seh.origin.r[15] = ret;
    g_seh.origin.r[18] = q[18] + 8;
    g_seh.code = (uint32_t)r->rcx;
    g_seh.noncontinuable = (r->rdx & 0x1) != 0;
    if (r->r8 != 0 && r->r8 < 0x10000) {
        /* 引数の個数と配列が直接来る形。 */
        uint32_t n = (uint32_t)r->r8;
        if (n > 15) {
            n = 15;
        }
        g_seh.nparams = n;
        for (uint32_t i = 0; i < n && i < 15; i++) {
            uint64_t v = 0;
            od_guest_read(r->r9 + (uint64_t)i * 8, &v, 8);
            g_seh.params[i] = v;
        }
    }
    g_seh.exc_address = ret;
    g_seh.cur = g_seh.origin;
    g_seh.walk_pc = ret;
    g_seh.phase = SEH_PH_SEARCH;
    g_seh.active = 1;
    g_seh.api_origin = 1;
    seh_advance();
    return 0;
}

/* RtlUnwindEx の配送開始 (段階 C5)。 */
static int64_t seh_rtl_unwind_ex(compat_regs *r) {
    uint64_t ctx_va = stack_arg(r, 5);
    if (ctx_va == 0 || seh_arena() == 0) {
        return 0;
    }
    seh_ctxw c;
    seh_ctx_load(ctx_va, &c);
    uint32_t code = 0xC0000027; /* UNWIND_EXCEPTION */
    uint32_t npar = 0;
    uint64_t pars[15];
    memset(pars, 0, sizeof(pars));
    if (r->r8 != 0) {
        uint32_t ec = 0;
        if (od_guest_read(r->r8, &ec, 4) == 0 && ec != 0) {
            code = ec;
        }
        /* ExceptionInformation を引き継ぐ
         * (libgcc は [1..3] にターゲット情報を置く)。 */
        uint32_t np = 0;
        if (od_guest_read(r->r8 + 0x18, &np, 4) == 0 &&
            np <= 15) {
            npar = np;
            for (uint32_t i = 0; i < np; i++) {
                od_guest_read(r->r8 + 0x20 + (uint64_t)i * 8,
                              &pars[i], 8);
            }
        }
    }
    /* 言語ハンドラの実行中に呼ばれた場合は配送の
     * 引き継ぎ (呼び出し側ハンドラの文脈は捨てる)。
     * 引き継いだ呼び出しの世代を控える: その呼び出し
     * 本人の戻りだけを配送から外すため。 */
    int nested = g_exn_inflight;
    memset(&g_seh, 0, sizeof(g_seh));
    g_seh.took_over = nested;
    g_seh.took_over_seq = g_exn_call_seq;
    g_seh.nparams = npar;
    for (int i = 0; i < 15; i++) {
        g_seh.params[i] = pars[i];
    }
    g_seh.origin = c;
    g_seh.cur = c;
    g_seh.code = code;
    g_seh.exc_address = c.r[15];
    g_seh.ret_value = r->r9;
    g_seh.ret_value_set = (r->r8 != 0);
    g_seh.phase = SEH_PH_UNWIND;
    g_seh.target_estab = r->rcx;
    g_seh.target_ip = r->rdx;
    g_seh.walk_pc = c.r[15];
    g_seh.active = 1;
    g_seh.api_origin = 0;
    seh_advance();
    return 0;
}

/* RtlCaptureContext (段階 C5): 呼び出し側の文脈を
 * 書き出す (RIP は戻りアドレス、RSP は戻った直後)。 */
static int64_t seh_rtl_capture(compat_regs *r) {
    if (r->rcx == 0) {
        return 0;
    }
    const uint64_t *q = (const uint64_t *)r;
    seh_ctxw c;
    memset(&c, 0, sizeof(c));
    for (int i = 0; i < 20; i++) {
        c.r[i] = q[i];
    }
    uint64_t ret = 0;
    seh_stack_rd64(q[18], &ret);
    c.r[15] = ret;
    c.r[18] = q[18] + 8;
    seh_ctx_store(r->rcx, &c);
    return 0;
}

/* RtlLookupFunctionEntry (段階 C5)。 */
static int64_t seh_rtl_lookup(compat_regs *r) {
    int mod = seh_module_of(r->rcx);
    if (mod < 0) {
        return 0;
    }
    seh_frame_info fi;
    memset(&fi, 0, sizeof(fi));
    if (seh_lookup_fe(mod, r->rcx, &fi) != 1) {
        return 0;
    }
    if (r->rdx != 0) {
        uint64_t base = g_modules[mod].base;
        od_guest_write(r->rdx, &base, 8);
    }
    return (int64_t)fi.fe_va;
}

/* RtlVirtualUnwind (段階 C5): ゲスト CONTEXT に
 * 1 フレーム分の巻き戻しを適用し、ハンドラ VA を
 * 返す。 */
static int64_t seh_rtl_virtual_unwind(compat_regs *r) {
    uint64_t fe_va = r->r9;
    uint64_t ctx_va = stack_arg(r, 5);
    uint64_t hdata_out = stack_arg(r, 6);
    uint64_t estab_out = stack_arg(r, 7);
    uint64_t ncp_va = stack_arg(r, 8);
    if (fe_va == 0 || ctx_va == 0) {
        return 0;
    }
    int mod = seh_module_of(fe_va);
    if (mod < 0) {
        return 0;
    }
    uint32_t begin, end, unwind;
    if (od_guest_read(fe_va, &begin, 4) != 0 ||
        od_guest_read(fe_va + 4, &end, 4) != 0 ||
        od_guest_read(fe_va + 8, &unwind, 4) != 0) {
        return 0;
    }
    seh_frame_info fi;
    memset(&fi, 0, sizeof(fi));
    fi.mod = mod;
    fi.begin_rva = begin;
    fi.end_rva = end;
    fi.unwind_rva = unwind;
    fi.fe_va = fe_va;
    fi.has_fe = 1;
    seh_ctxw c;
    seh_ctx_load(ctx_va, &c);
    if (seh_frame_fill(&fi, &c, r->r8) != 0) {
        return 0;
    }
    if (seh_apply_unwind(&c, &fi, r->r8) != 0) {
        return 0;
    }
    seh_ctx_store(ctx_va, &c);
    if (hdata_out != 0) {
        od_guest_write(hdata_out, &fi.hdata, 8);
    }
    if (estab_out != 0) {
        od_guest_write(estab_out, &fi.estab, 8);
    }
    if (ncp_va != 0) {
        /* KNONVOLATILE_CONTEXT_POINTERS: 浮動小数点
         * 16 個の後に整数 16 個 (レジスタ番号順)。
         * 復元先 CONTEXT フィールドへのポインタを
         * 置く (この呼び出しで動いたレジスタだけでは
         * なく、非揮発レジスタ全般を指す)。 */
        uint64_t zero = 0;
        for (int i = 0; i < 16; i++) {
            od_guest_write(ncp_va + (uint64_t)i * 8, &zero, 8);
        }
        static const int nv[9] = {3, 5, 6, 7, 12, 13, 14, 15, 4};
        for (int i = 0; i < 9; i++) {
            int reg = nv[i];
            uint64_t p = ctx_va + seh_reg_ctxoff[reg];
            if (reg == 4) {
                p = ctx_va + 0x98; /* Rsp */
            }
            od_guest_write(ncp_va + 128 + (uint64_t)reg * 8,
                           &p, 8);
        }
        uint64_t rip_p = ctx_va + 0xF8;
        (void)rip_p;
    }
    return (int64_t)fi.handler;
}

static int64_t pe_win32_dispatch_inner(uint32_t index,
                                       compat_regs *r) {
    const char *fn;
    if (index >= PE_MAX_IMPORTS + PE_DYN_STUBS) {
        /* DLL のホストインポート経由 (段階 C5)。名前は
         * 登録時に複写済みで、振り分けは名前だけで行う
         * (crt_dispatch 等と同じ)。 */
        uint32_t di = index - PE_MAX_IMPORTS - PE_DYN_STUBS;
        if (di >= (uint32_t)g_dllimp_count ||
            !g_dllimp[di].used) {
            return -COMPAT_ENOSYS;
        }
        fn = g_dllimp[di].func;
    } else if (index >= PE_MAX_IMPORTS) {
        /* 動的スタブ経由 (段階 C3)。添字は
         * index - PE_MAX_IMPORTS。 */
        uint32_t di = index - PE_MAX_IMPORTS;
        if (di >= (uint32_t)g_dyn_count) {
            return -COMPAT_ENOSYS;
        }
        fn = g_dyn[di].func;
    } else {
        if (g_pe == NULL ||
            index >= (uint32_t)g_pe->import_count) {
            return -COMPAT_ENOSYS;
        }
        fn = g_pe->imports[index].func;
    }
    int64_t gui_out;
    if (pe_gui_dispatch(fn, r, &gui_out)) {
        return gui_out;
    }
    int64_t crt_out;
    if (crt_dispatch(fn, r, &crt_out)) {
        return crt_out;
    }
    /* 段階 C4 のスレッドと同期。 */
    int64_t thr_out;
    if (thread_dispatch(fn, r, &thr_out)) {
        return thr_out;
    }
    if (strcmp(fn, "ExitProcess") == 0 ||
        strcmp(fn, "TerminateProcess") == 0) {
        uint64_t code = (fn[0] == 'E') ? r->rcx : r->rdx;
        compat_exit_pending = 1;
        compat_exit_code = (int)(code & 0x7FFFFFFF);
        return 0;
    }
    if (strcmp(fn, "GetStdHandle") == 0) {
        int32_t which = (int32_t)(uint32_t)r->rcx;
        if (which == -10) {
            return 0;
        }
        if (which == -11) {
            return 1;
        }
        if (which == -12) {
            return 2;
        }
        return -1;
    }
    if (strcmp(fn, "WriteFile") == 0 ||
        strcmp(fn, "WriteConsoleA") == 0) {
        return win_write_file(r->rcx, r->rdx, r->r8, r->r9);
    }
    if (strcmp(fn, "ReadFile") == 0 ||
        strcmp(fn, "ReadConsoleA") == 0) {
        return win_read_file(r->rcx, r->rdx, r->r8, r->r9);
    }
    if (strcmp(fn, "CreateFileA") == 0) {
        return win_create_file(r);
    }
    if (strcmp(fn, "CloseHandle") == 0) {
        return win_close_handle(r->rcx);
    }
    if (strcmp(fn, "FlushFileBuffers") == 0) {
        pe_file *f = pe_file_of(r->rcx);
        if (f != NULL && f->write_mode) {
            return pe_file_flush(f) ? 1 : 0;
        }
        return 1;
    }
    if (strcmp(fn, "GetCommandLineA") == 0) {
        return (int64_t)g_pe_io.cmdline_va;
    }
    if (strcmp(fn, "GetProcessHeap") == 0) {
        return 0x10000;
    }
    if (strcmp(fn, "HeapAlloc") == 0) {
        /* HeapAlloc(heap, flags, bytes)。HEAP_ZERO_MEMORY
         * (0x8) のときはゼロで埋める。 */
        uint64_t p = heap_alloc(r->r8);
        if (p == 0) {
            g_last_error = 8; /* 領域不足 */
            return 0;
        }
        if ((r->rdx & 0x8) != 0) {
            memset((void *)(uintptr_t)p, 0, (size_t)r->r8);
        }
        return (int64_t)p;
    }
    if (strcmp(fn, "HeapFree") == 0) {
        /* HeapFree(heap, flags, ptr)。段階 C1 で実解放に
         * なった。無効なポインタは 0 で可視に失敗する。 */
        if (!heap_free(r->r8)) {
            g_last_error = 87; /* パラメータ不正 */
            return 0;
        }
        return 1;
    }
    if (strcmp(fn, "HeapReAlloc") == 0) {
        /* HeapReAlloc(heap, flags, ptr, bytes)。 */
        uint64_t p = heap_realloc(r->r8, r->r9);
        if (p == 0 && r->r9 != 0) {
            g_last_error = 8;
        }
        return (int64_t)p;
    }
    if (strcmp(fn, "HeapSize") == 0) {
        return (int64_t)heap_size_of(r->r8);
    }
    if (strcmp(fn, "VirtualAlloc") == 0) {
        if (r->rcx != 0) {
            return 0; /* 場所の指定は未対応 */
        }
        /* 予約とコミットは区別せず即時コミット (pe.h)。 */
        return (int64_t)heap_alloc(r->rdx);
    }
    if (strcmp(fn, "VirtualFree") == 0) {
        /* ヒープブロックの先頭に対しては実解放する。
         * それ以外のページ単位の解放は未実装で、従来
         * どおり受け取るだけ (pe.h に明記)。 */
        if (r->rcx != 0) {
            heap_free(r->rcx);
        }
        return 1;
    }
    if (strcmp(fn, "Sleep") == 0) {
        /* 段階 C4: スレッドが存在すればスケジューラを
         * 経由する (他のスレッドに番を渡す)。無ければ
         * 従来どおりホスト側で眠る。 */
        if (thread_sleep((uint32_t)r->rcx)) {
            return 0;
        }
        if (g_pe_io.sleep_ms != NULL) {
            g_pe_io.sleep_ms((uint32_t)r->rcx);
        }
        return 0;
    }
    if (strcmp(fn, "GetTickCount") == 0) {
        return (g_pe_io.tick_ms != NULL) ? g_pe_io.tick_ms() : 0;
    }
    if (strcmp(fn, "GetTickCount64") == 0) {
        return (g_pe_io.tick_ms != NULL) ? g_pe_io.tick_ms() : 0;
    }
    if (strcmp(fn, "GetLastError") == 0) {
        return g_last_error;
    }
    if (strcmp(fn, "SetConsoleTitleA") == 0) {
        return 1; /* 見出しは表示先が無いので受け取るだけ */
    }
    if (strcmp(fn, "GetCurrentProcessId") == 0) {
        return 1;
    }
    if (strcmp(fn, "IsDebuggerPresent") == 0) {
        return 0;
    }
    if (strcmp(fn, "GetCurrentThreadId") == 0) {
        /* 段階 C4: 実行中スレッドの ID を返す。 */
        return thr_tid(g_thread_cur);
    }
    if (strcmp(fn, "GetThreadId") == 0) {
        /* 段階 C5: スレッドハンドルから ID を引く
         * (静的リンクの C++ ランタイムが要求する)。 */
        uint64_t h = r->rcx;
        if (h == 0xFFFFFFFFFFFFFFFEULL) {
            return thr_tid(g_thread_cur);
        }
        pe_sync_obj *o = sync_of(h);
        if (o != NULL && o->used && o->kind == SYNC_THREAD) {
            return thr_tid(o->thread_slot);
        }
        g_last_error = 6;
        return 0;
    }
    if (strcmp(fn, "GetFileSize") == 0) {
        uint64_t h = r->rcx;
        uint64_t high_ptr = r->rdx;
        if (h <= 2) {
            g_last_error = 6;
            return 0xFFFFFFFFu;
        }
        pe_file *f = pe_file_of(h);
        if (f == NULL) {
            g_last_error = 6;
            return 0xFFFFFFFFu;
        }
        uint64_t size = f->size;
        if (high_ptr != 0) {
            if (guest_write_u32(high_ptr,
                                (uint32_t)(size >> 32)) != 0) {
                g_last_error = 998;
                return 0xFFFFFFFFu;
            }
        }
        return (int64_t)(uint32_t)size;
    }
    if (strcmp(fn, "SetFilePointer") == 0) {
        uint64_t h = r->rcx;
        int32_t low = (int32_t)(uint32_t)r->rdx;
        uint64_t high_ptr = r->r8;
        uint32_t method = (uint32_t)r->r9;
        pe_file *f = pe_file_of(h);
        if (f == NULL) {
            g_last_error = 6;
            return 0xFFFFFFFFu;
        }
        int64_t base = 0;
        if (method == 0) { /* FILE_BEGIN */
            base = 0;
        } else if (method == 1) { /* FILE_CURRENT */
            base = (int64_t)f->off;
        } else if (method == 2) { /* FILE_END */
            base = (int64_t)f->size;
        } else {
            g_last_error = 87; /* ERROR_INVALID_PARAMETER */
            return 0xFFFFFFFFu;
        }
        int64_t dist = (int64_t)low;
        if (high_ptr != 0) {
            if (!compat_ptr_ok(high_ptr, 4)) {
                g_last_error = 998;
                return 0xFFFFFFFFu;
            }
            dist |= (int64_t)(int32_t)(
                *(uint32_t *)(uintptr_t)high_ptr) << 32;
        }
        int64_t at = base + dist;
        if (at < 0) {
            g_last_error = 87;
            return 0xFFFFFFFFu;
        }
        f->off = (size_t)at;
        return (int64_t)(uint32_t)at;
    }
    if (strcmp(fn, "GetFileAttributesA") == 0) {
        char name[256];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0) {
            g_last_error = 123;
            return 0xFFFFFFFFu;
        }
        if (pe_path_protected(name)) {
            g_last_error = 5;
            return 0xFFFFFFFFu;
        }
        if (vfs_exists(name) != 1) {
            /* ディレクトリ扱い: その接頭辞のファイルがあれば */
            size_t nl = strlen(name);
            int is_dir = 0;
            int count = vfs_file_count();
            for (int i = 0; i < count; i++) {
                const char *fn2 = vfs_file_name(i);
                if (fn2 != NULL && strncmp(fn2, name, nl) == 0 &&
                    fn2[nl] == '/') {
                    is_dir = 1;
                }
            }
            if (!is_dir) {
                g_last_error = 2;
                return 0xFFFFFFFFu;
            }
            return 0x10; /* FILE_ATTRIBUTE_DIRECTORY */
        }
        return 0x80; /* FILE_ATTRIBUTE_NORMAL */
    }
    if (strcmp(fn, "DeleteFileA") == 0) {
        char name[256];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0) {
            g_last_error = 123;
            return 0;
        }
        if (pe_path_protected(name)) {
            g_last_error = 5;
            return 0;
        }
        if (vfs_delete(name) != 0) {
            g_last_error = 2;
            return 0;
        }
        return 1;
    }
    if (strcmp(fn, "CopyFileA") == 0 ||
        strcmp(fn, "MoveFileA") == 0) {
        char src[256], dst[256];
        int is_move = (fn[0] == 'M');
        if (guest_copy_in_str(r->rcx, src, sizeof(src)) != 0 ||
            guest_copy_in_str(r->rdx, dst, sizeof(dst)) != 0) {
            g_last_error = 123;
            return 0;
        }
        int fail_if_exists = (r->r8 != 0);
        if (pe_path_protected(src) || pe_path_protected(dst)) {
            g_last_error = 5;
            return 0;
        }
        if (fail_if_exists && vfs_exists(dst) == 1) {
            g_last_error = 80; /* ERROR_FILE_EXISTS */
            return 0;
        }
        size_t len = 0;
        const char *data = vfs_read_ptr(src, &len);
        if (data == NULL) {
            g_last_error = 2;
            return 0;
        }
        if (vfs_write(dst, data, len) != 0) {
            g_last_error = 112; /* ERROR_DISK_FULL 相当 */
            return 0;
        }
        if (is_move) {
            vfs_delete(src);
        }
        return 1;
    }
    if (strcmp(fn, "GetCurrentDirectoryA") == 0) {
        uint32_t cap = (uint32_t)r->rcx;
        uint64_t buf = r->rdx;
        size_t n = strlen(g_pe_cwd);
        if (cap == 0) {
            return (int64_t)(n + 1);
        }
        if (cap < n + 1 || !compat_ptr_ok(buf, n + 1)) {
            g_last_error = 122; /* ERROR_INSUFFICIENT_BUFFER */
            return 0;
        }
        memcpy((void *)(uintptr_t)buf, g_pe_cwd, n + 1);
        return (int64_t)n;
    }
    if (strcmp(fn, "SetCurrentDirectoryA") == 0) {
        char path[64];
        if (guest_copy_in_str(r->rcx, path, sizeof(path)) != 0) {
            g_last_error = 123;
            return 0;
        }
        if (strcmp(path, ".\\") == 0 || strcmp(path, ".") == 0 ||
            strcmp(path, "") == 0) {
            g_pe_cwd[0] = '.';
            g_pe_cwd[1] = '\\';
            g_pe_cwd[2] = '\0';
            return 1;
        }
        /* 接頭辞として VFS にあるパスだけ受け入れる。 */
        size_t nl = strlen(path);
        while (nl > 0 && (path[nl - 1] == '\\' ||
                          path[nl - 1] == '/')) {
            nl--;
        }
        int ok = 0;
        int count = vfs_file_count();
        for (int i = 0; i < count; i++) {
            const char *fn2 = vfs_file_name(i);
            if (fn2 != NULL && strncmp(fn2, path, nl) == 0 &&
                fn2[nl] == '/') {
                ok = 1;
            }
        }
        if (!ok) {
            g_last_error = 3; /* ERROR_PATH_NOT_FOUND */
            return 0;
        }
        if (nl + 2 > sizeof(g_pe_cwd)) {
            g_last_error = 206; /* ERROR_FILENAME_EXCED_RANGE */
            return 0;
        }
        memcpy(g_pe_cwd, path, nl);
        g_pe_cwd[nl] = '\\';
        g_pe_cwd[nl + 1] = '\0';
        return 1;
    }
    if (strcmp(fn, "GetEnvironmentVariableA") == 0) {
        char name[32];
        uint32_t cap = (uint32_t)r->r8;
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0) {
            g_last_error = 123;
            return 0;
        }
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (g_pe_env[i].used &&
                strcmp(g_pe_env[i].name, name) == 0) {
                size_t n = strlen(g_pe_env[i].value);
                if (cap == 0) {
                    return (int64_t)(n + 1);
                }
                if (cap < n + 1 ||
                    !compat_ptr_ok(r->rdx, n + 1)) {
                    g_last_error = 122;
                    return 0;
                }
                memcpy((void *)(uintptr_t)r->rdx,
                       g_pe_env[i].value, n + 1);
                return (int64_t)n;
            }
        }
        g_last_error = 203; /* ERROR_ENVVAR_NOT_FOUND */
        return 0;
    }
    if (strcmp(fn, "SetEnvironmentVariableA") == 0) {
        char name[32], value[64];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0 ||
            (r->rdx != 0 &&
             guest_copy_in_str(r->rdx, value, sizeof(value)) != 0)) {
            g_last_error = 123;
            return 0;
        }
        if (r->rdx == 0) { /* 削除 */
            for (int i = 0; i < PE_MAX_ENV; i++) {
                if (g_pe_env[i].used &&
                    strcmp(g_pe_env[i].name, name) == 0) {
                    g_pe_env[i].used = 0;
                }
            }
            return 1;
        }
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (g_pe_env[i].used &&
                strcmp(g_pe_env[i].name, name) == 0) {
                size_t vl = strlen(value);
                if (vl + 1 > sizeof(g_pe_env[i].value)) {
                    vl = sizeof(g_pe_env[i].value) - 1;
                }
                memcpy(g_pe_env[i].value, value, vl);
                g_pe_env[i].value[vl] = '\0';
                return 1;
            }
        }
        for (int i = 0; i < PE_MAX_ENV; i++) {
            if (!g_pe_env[i].used) {
                g_pe_env[i].used = 1;
                size_t nl2 = strlen(name);
                if (nl2 + 1 > sizeof(g_pe_env[i].name)) {
                    nl2 = sizeof(g_pe_env[i].name) - 1;
                }
                memcpy(g_pe_env[i].name, name, nl2);
                g_pe_env[i].name[nl2] = '\0';
                size_t vl = strlen(value);
                if (vl + 1 > sizeof(g_pe_env[i].value)) {
                    vl = sizeof(g_pe_env[i].value) - 1;
                }
                memcpy(g_pe_env[i].value, value, vl);
                g_pe_env[i].value[vl] = '\0';
                return 1;
            }
        }
        g_last_error = 122;
        return 0;
    }
    /* ---- SEH (段階 C5) ---- */
    if (strcmp(fn, "RaiseException") == 0) {
        return seh_raise(r);
    }
    if (strcmp(fn, "RtlCaptureContext") == 0) {
        return seh_rtl_capture(r);
    }
    if (strcmp(fn, "RtlLookupFunctionEntry") == 0) {
        return seh_rtl_lookup(r);
    }
    if (strcmp(fn, "RtlVirtualUnwind") == 0) {
        return seh_rtl_virtual_unwind(r);
    }
    if (strcmp(fn, "RtlUnwindEx") == 0) {
        return seh_rtl_unwind_ex(r);
    }
    /* ---- 動的解決 (段階 C3 ホスト DLL + 段階 C5
     * 実ファイル DLL) ---- */
    if (strcmp(fn, "LoadLibraryA") == 0 ||
        strcmp(fn, "LoadLibraryExA") == 0) {
        if (fn[11] == 'E' && r->r8 != 0) {
            /* フラグ付き (データファイル扱い等) は
             * 未対応で可視に失敗させる。 */
            g_last_error = 87;
            return 0;
        }
        char name[256];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) !=
            0) {
            g_last_error = 126;
            return 0;
        }
        uint32_t cat = 0;
        int kind = hostmod_lookup(name, &cat);
        if (kind != PE_DLL_NONE) {
            return (int64_t)hostmod_handle(kind, cat);
        }
        /* 実ファイル DLL (段階 C5): アプリと同一
         * フォルダのみ。パス形式の名前は丸ごと拒否
         * する (フォルダ外参照の可視な失敗)。 */
        if (pe_dll_name_ok(name) != 0) {
            g_last_error = 126;
            return 0;
        }
        char cand[PE_DLL_NAME_LEN];
        size_t nl = strlen(name);
        if (nl >= sizeof(cand)) {
            g_last_error = 126;
            return 0;
        }
        memcpy(cand, name, nl + 1);
        int has_dll = 0;
        if (nl > 4) {
            const char *t = cand + nl - 4;
            has_dll = (t[0] == '.' &&
                       (t[1] == 'd' || t[1] == 'D') &&
                       (t[2] == 'l' || t[2] == 'L') &&
                       (t[3] == 'l' || t[3] == 'L'));
        }
        if (!has_dll) {
            if (nl + 4 >= sizeof(cand)) {
                g_last_error = 126;
                return 0;
            }
            memcpy(cand + nl, ".dll", 5);
        }
        if (g_ds.active) {
            /* DllMain の中からの入れ子 LoadLibrary は
             * 状態機械が単一のため可視に拒否する。 */
            g_last_error = 1114;
            return 0;
        }
        return dllsvc_begin_load(cand);
    }
    if (strcmp(fn, "GetProcAddress") == 0) {
        int kind;
        uint32_t cat;
        if (!hostmod_from_handle(r->rcx, &kind, &cat)) {
            /* 実ファイル DLL のハンドルか (段階 C5)。 */
            const pe_module *mm =
                pe_module_by_base(r->rcx);
            if (mm == NULL || mm->detached) {
                g_last_error = 6;
                return 0;
            }
            int midx = (int)(mm - pe_module_at(0));
            uint64_t va = 0;
            int er;
            if (r->rdx < 0x10000) {
                er = pe_module_export_va(
                    midx, NULL, (uint32_t)r->rdx, &va);
            } else {
                char fname[PE_IMPORT_NAME_LEN];
                if (guest_copy_in_str(r->rdx, fname,
                                      sizeof(fname)) != 0) {
                    g_last_error = 127;
                    return 0;
                }
                er = pe_module_export_va(midx, fname, 0,
                                         &va);
            }
            if (er != 0) {
                /* 無い名前 / フォワーダは 127。 */
                g_last_error = 127;
                return 0;
            }
            return (int64_t)va;
        }
        if (r->rdx < 0x10000) {
            /* ホスト DLL への序数指定は未対応
             * (可視に失敗)。 */
            g_last_error = 127;
            return 0;
        }
        char fname[64];
        if (guest_copy_in_str(r->rdx, fname, sizeof(fname)) !=
            0) {
            g_last_error = 127;
            return 0;
        }
        /* データシンボルは実体のアドレスを返す。 */
        pe_import imp;
        memset(&imp, 0, sizeof(imp));
        char canon[PE_DLL_NAME_LEN];
        const char *dn = hostmod_canon_name(kind, cat, canon,
                                            sizeof(canon));
        if (dn == NULL) {
            g_last_error = 127;
            return 0;
        }
        size_t dl = strlen(dn);
        if (dl >= sizeof(imp.dll)) {
            g_last_error = 127;
            return 0;
        }
        memcpy(imp.dll, dn, dl + 1);
        size_t fl = strlen(fname);
        if (fl >= sizeof(imp.func)) {
            g_last_error = 127;
            return 0;
        }
        memcpy(imp.func, fname, fl + 1);
        if (pe_import_is_data(&imp)) {
            uint64_t va =
                pe_data_import_va(&imp, crtdata_va());
            if (va == 0) {
                g_last_error = 127;
                return 0;
            }
            return (int64_t)va;
        }
        const char *fp = hostmod_func_ptr(kind, cat, fname);
        if (fp == NULL) {
            /* 実在しない名前は NULL + 127。 */
            g_last_error = 127;
            return 0;
        }
        int di = dyn_intern(kind, cat, fp);
        if (di < 0) {
            g_last_error = 8;
            return 0;
        }
        return (int64_t)(g_pe_io.dyn_stub_va +
                         (uint64_t)di * 16);
    }
    if (strcmp(fn, "FreeLibrary") == 0) {
        int kind;
        uint32_t cat;
        if (!hostmod_from_handle(r->rcx, &kind, &cat)) {
            /* 実ファイル DLL (段階 C5)。 */
            if (pe_module_by_base(r->rcx) == NULL) {
                g_last_error = 6;
                return 0;
            }
            if (g_ds.active) {
                g_last_error = 1114;
                return 0;
            }
            return dllsvc_begin_free(r->rcx);
        }
        /* ホスト DLL は常駐。参照数えは持たない。 */
        return 1;
    }
    if (strcmp(fn, "GetModuleFileNameA") == 0) {
        uint64_t buf = r->rdx;
        uint32_t cap = (uint32_t)r->r8;
        const char *name = g_pe_io.image_name;
        char canon[PE_DLL_NAME_LEN];
        if (r->rcx != 0) {
            /* 擬似ハンドルなら、その DLL の正規名。 */
            int kind;
            uint32_t cat;
            if (hostmod_from_handle(r->rcx, &kind, &cat)) {
                name = hostmod_canon_name(kind, cat, canon,
                                          sizeof(canon));
                if (name == NULL) {
                    g_last_error = 6;
                    return 0;
                }
            } else {
                /* 実ファイル DLL のハンドル (段階 C5)。 */
                const pe_module *mm =
                    pe_module_by_base(r->rcx);
                if (mm != NULL) {
                    name = mm->name;
                }
            }
        }
        if (name == NULL) {
            name = "";
        }
        size_t n = strlen(name);
        if (cap == 0) {
            return 0;
        }
        if (cap <= n) {
            if (!compat_ptr_ok(buf, cap)) {
                g_last_error = 998;
                return 0;
            }
            memcpy((void *)(uintptr_t)buf, name, cap);
            return (int64_t)cap;
        }
        if (guest_copy_out_str(buf, name, cap) != 0) {
            g_last_error = 998;
            return 0;
        }
        return (int64_t)n;
    }
    if (strcmp(fn, "GetModuleHandleA") == 0) {
        if (r->rcx == 0) {
            return (int64_t)g_pe->image_base;
        }
        char name[64];
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0) {
            return 0;
        }
        const char *img = g_pe_io.image_name;
        if (img != NULL && strcmp(name, img) == 0) {
            return (int64_t)g_pe->image_base;
        }
        /* ホスト DLL 名なら擬似ハンドル (段階 C3)。 */
        uint32_t cat = 0;
        int kind = hostmod_lookup(name, &cat);
        if (kind != PE_DLL_NONE) {
            return (int64_t)hostmod_handle(kind, cat);
        }
        /* 読み込み済みの実ファイル DLL (段階 C5)。 */
        const pe_module *mm = pe_module_by_name(name);
        if (mm != NULL && !mm->detached) {
            return (int64_t)mm->base;
        }
        g_last_error = 126;
        return 0;
    }
    if (strcmp(fn, "GetVersion") == 0) {
        /* 10.0 build 19045。 */
        return (int64_t)((19045u << 16) | (0u << 8) | 10u);
    }
    if (strcmp(fn, "GetSystemTime") == 0 ||
        strcmp(fn, "GetLocalTime") == 0) {
        uint64_t unix = (g_pe_io.unix_time != NULL)
                            ? g_pe_io.unix_time()
                            : 0;
        uint16_t st[8];
        unix_to_systemtime(unix, st);
        if (!compat_ptr_ok(r->rcx, 16)) {
            g_last_error = 998;
            return 0;
        }
        for (int i = 0; i < 8; i++) {
            if (guest_write_u16(r->rcx + (uint64_t)i * 2,
                                st[i]) != 0) {
                g_last_error = 998;
                return 0;
            }
        }
        return 0;
    }
    if (strcmp(fn, "GetConsoleMode") == 0) {
        if (guest_write_u32(r->rdx, 0x7) != 0) {
            g_last_error = 998;
            return 0;
        }
        return 1;
    }
    if (strcmp(fn, "SetConsoleMode") == 0) {
        return 1; /* モードは保持しない (表示先が無いため) */
    }
    if (strcmp(fn, "GetConsoleScreenBufferInfo") == 0) {
        if (!compat_ptr_ok(r->rcx, 22)) {
            g_last_error = 998;
            return 0;
        }
        uint8_t *p = (uint8_t *)(uintptr_t)r->rcx;
        memset(p, 0, 22);
        *(uint16_t *)(p + 0) = 80;   /* dwSize.X */
        *(uint16_t *)(p + 2) = 25;   /* dwSize.Y */
        *(uint16_t *)(p + 4) = 0;    /* dwCursorPosition.X */
        *(uint16_t *)(p + 6) = 0;    /* dwCursorPosition.Y */
        *(uint16_t *)(p + 8) = 7;    /* wAttributes */
        *(uint16_t *)(p + 10) = 0;   /* srWindow.Left */
        *(uint16_t *)(p + 12) = 0;   /* srWindow.Top */
        *(uint16_t *)(p + 14) = 79;  /* srWindow.Right */
        *(uint16_t *)(p + 16) = 24;  /* srWindow.Bottom */
        *(uint16_t *)(p + 18) = 80;  /* dwMaximumWindowSize.X */
        *(uint16_t *)(p + 20) = 25;  /* dwMaximumWindowSize.Y */
        return 1;
    }
    if (strcmp(fn, "GetTempPathA") == 0) {
        uint32_t cap = (uint32_t)r->rcx;
        uint64_t buf = r->rdx;
        if (cap == 0) {
            return 3;
        }
        if (cap < 3 || !compat_ptr_ok(buf, 3)) {
            g_last_error = 122;
            return 0;
        }
        memcpy((void *)(uintptr_t)buf, ".\\", 3);
        return 2;
    }
    if (strcmp(fn, "GetFullPathNameA") == 0) {
        char name[256];
        uint32_t cap = (uint32_t)r->rdx;
        uint64_t buf = r->r8;
        if (guest_copy_in_str(r->rcx, name, sizeof(name)) != 0) {
            g_last_error = 123;
            return 0;
        }
        size_t n = strlen(name);
        if (cap == 0) {
            return (int64_t)(n + 1);
        }
        if (cap < n + 1 || !compat_ptr_ok(buf, n + 1)) {
            g_last_error = 122;
            return 0;
        }
        memcpy((void *)(uintptr_t)buf, name, n + 1);
        if (r->r9 != 0) {
            /* lpFilePart: ファイル名部分へのポインタ (64 ビット)。 */
            const char *base = name;
            for (size_t i = 0; i < n; i++) {
                if (name[i] == '\\' || name[i] == '/') {
                    base = name + i + 1;
                }
            }
            uint64_t part_va = buf + (uint64_t)(base - name);
            if (!compat_ptr_ok(r->r9, 8)) {
                g_last_error = 998;
                return 0;
            }
            *(uint64_t *)(uintptr_t)r->r9 = part_va;
        }
        return (int64_t)n;
    }
    if (strcmp(fn, "FindFirstFileA") == 0) {
        char pattern[64];
        if (guest_copy_in_str(r->rcx, pattern, sizeof(pattern)) != 0) {
            g_last_error = 123;
            return -1;
        }
        int count = vfs_file_count();
        for (int i = 0; i < count; i++) {
            const char *fn2 = vfs_file_name(i);
            if (fn2 != NULL && find_pattern_match(pattern, fn2)) {
                for (int s = 0; s < PE_MAX_FINDS; s++) {
                    if (!g_pe_finds[s].used) {
                        g_pe_finds[s].used = 1;
                        size_t pl = strlen(pattern);
                        if (pl + 1 > sizeof(g_pe_finds[s].pattern)) {
                            pl = sizeof(g_pe_finds[s].pattern) - 1;
                        }
                        memcpy(g_pe_finds[s].pattern, pattern, pl);
                        g_pe_finds[s].pattern[pl] = '\0';
                        g_pe_finds[s].next_index = i + 1;
                        if (find_fill(r->rdx, i) != 0) {
                            g_pe_finds[s].used = 0;
                            g_last_error = 998;
                            return -1;
                        }
                        return (int64_t)(0x200 + s);
                    }
                }
                g_last_error = 4;
                return -1;
            }
        }
        g_last_error = 2;
        return -1;
    }
    if (strcmp(fn, "FindNextFileA") == 0) {
        uint64_t h = r->rcx;
        if (h < 0x200 || h >= 0x200 + PE_MAX_FINDS) {
            g_last_error = 6;
            return 0;
        }
        pe_find *f = &g_pe_finds[h - 0x200];
        if (!f->used) {
            g_last_error = 6;
            return 0;
        }
        int count = vfs_file_count();
        for (int i = f->next_index; i < count; i++) {
            const char *fn2 = vfs_file_name(i);
            if (fn2 != NULL &&
                find_pattern_match(f->pattern, fn2)) {
                f->next_index = i + 1;
                if (find_fill(r->rdx, i) != 0) {
                    g_last_error = 998;
                    return 0;
                }
                return 1;
            }
        }
        g_last_error = 18; /* ERROR_NO_MORE_FILES */
        return 0;
    }
    if (strcmp(fn, "FindClose") == 0) {
        uint64_t h = r->rcx;
        if (h >= 0x200 && h < 0x200 + PE_MAX_FINDS) {
            g_pe_finds[h - 0x200].used = 0;
            return 1;
        }
        g_last_error = 6;
        return 0;
    }
    if (strcmp(fn, "SetLastError") == 0) {
        g_last_error = (uint32_t)r->rcx;
        return 0;
    }
    if (strcmp(fn, "GetComputerNameA") == 0) {
        /* lpBuffer=rcx, lpnSize=rdx (DWORD へのポインタ)。 */
        const char *name = "PRISM";
        size_t n = strlen(name);
        if (r->rdx == 0 || !compat_ptr_ok(r->rdx, 4)) {
            g_last_error = 998;
            return 0;
        }
        uint32_t cap = *(uint32_t *)(uintptr_t)r->rdx;
        if (cap < n + 1 || !compat_ptr_ok(r->rcx, n + 1)) {
            g_last_error = 122;
            *(uint32_t *)(uintptr_t)r->rdx = (uint32_t)(n + 1);
            return 0;
        }
        memcpy((void *)(uintptr_t)r->rcx, name, n + 1);
        *(uint32_t *)(uintptr_t)r->rdx = (uint32_t)n;
        return 1;
    }
    if (strcmp(fn, "GetUserNameA") == 0) {
        /* lpBuffer=rcx, pcbBuffer=rdx (DWORD へのポインタ)。 */
        const char *name = "admin";
        size_t n = strlen(name);
        if (r->rdx == 0 || !compat_ptr_ok(r->rdx, 4)) {
            g_last_error = 998;
            return 0;
        }
        uint32_t cap = *(uint32_t *)(uintptr_t)r->rdx;
        if (cap < n + 1 || !compat_ptr_ok(r->rcx, n + 1)) {
            g_last_error = 122;
            *(uint32_t *)(uintptr_t)r->rdx = (uint32_t)(n + 1);
            return 0;
        }
        memcpy((void *)(uintptr_t)r->rcx, name, n + 1);
        *(uint32_t *)(uintptr_t)r->rdx = (uint32_t)n;
        return 1;
    }
    if (strcmp(fn, "GetSystemInfo") == 0) {
        /* SYSTEM_INFO は 64 ビットで 48 バイト。 */
        if (!compat_ptr_ok(r->rcx, 48)) {
            g_last_error = 998;
            return 0;
        }
        uint8_t *p = (uint8_t *)(uintptr_t)r->rcx;
        memset(p, 0, 48);
        *(uint16_t *)(p + 0) = 9;    /* PROCESSOR_ARCHITECTURE_AMD64 */
        *(uint16_t *)(p + 2) = 0;
        *(uint32_t *)(p + 4) = 4096; /* dwPageSize */
        *(uint64_t *)(p + 8) = 0x10000; /* lpMinimumApplicationAddress */
        *(uint64_t *)(p + 16) = 0x7FFEFFFF; /* lpMaximumApplicationAddress */
        *(uint64_t *)(p + 24) = 1;   /* dwActiveProcessorMask */
        *(uint32_t *)(p + 32) = 1;   /* dwNumberOfProcessors */
        *(uint32_t *)(p + 36) = 8664; /* dwProcessorType */
        *(uint32_t *)(p + 40) = 65536; /* dwAllocationGranularity */
        *(uint16_t *)(p + 44) = 6;   /* wProcessorLevel */
        *(uint16_t *)(p + 46) = 0;   /* wProcessorRevision */
        return 0;
    }
    if (strcmp(fn, "GetStartupInfoA") == 0) {
        /* STARTUPINFOA は 64 ビットで 96 バイト。 */
        if (!compat_ptr_ok(r->rcx, 96)) {
            g_last_error = 998;
            return 0;
        }
        memset((void *)(uintptr_t)r->rcx, 0, 96);
        *(uint32_t *)(uintptr_t)r->rcx = 96; /* cb */
        return 0;
    }
    if (strcmp(fn, "WriteConsoleW") == 0) {
        if (!compat_ptr_ok(r->rdx, (size_t)r->r8 * 2)) {
            g_last_error = 998;
            return 0;
        }
        char tmp[1024];
        size_t n = (size_t)r->r8;
        if (n > sizeof(tmp) - 1) {
            n = sizeof(tmp) - 1;
        }
        const uint16_t *w = (const uint16_t *)(uintptr_t)r->rdx;
        for (size_t i = 0; i < n; i++) {
            tmp[i] = (w[i] < 0x80) ? (char)w[i] : '?';
        }
        tmp[n] = '\0';
        write_out(tmp, n);
        if (r->r9 != 0) {
            if (guest_write_u32(r->r9, (uint32_t)r->r8) != 0) {
                g_last_error = 998;
                return 0;
            }
        }
        return 1;
    }
    if (strcmp(fn, "ReadConsoleW") == 0) {
        if (g_pe_io.io == NULL || g_pe_io.io->read_in == NULL) {
            return 0;
        }
        if (!compat_ptr_ok(r->rdx, (size_t)r->r8 * 2)) {
            g_last_error = 998;
            return 0;
        }
        char tmp[1024];
        size_t cap = (size_t)r->r8;
        if (cap > sizeof(tmp) - 1) {
            cap = sizeof(tmp) - 1;
        }
        int got = g_pe_io.io->read_in(tmp, cap);
        if (got < 0) {
            got = 0;
        }
        uint16_t *w = (uint16_t *)(uintptr_t)r->rdx;
        for (int i = 0; i < got; i++) {
            w[i] = (uint16_t)(uint8_t)tmp[i];
        }
        if (r->r9 != 0) {
            if (guest_write_u32(r->r9, (uint32_t)got) != 0) {
                g_last_error = 998;
                return 0;
            }
        }
        return 1;
    }
    if (strcmp(fn, "GetDiskFreeSpaceA") == 0) {
        if (!compat_ptr_ok(r->rdx, 4) ||
            !compat_ptr_ok(r->r8, 4) ||
            !compat_ptr_ok(r->r9, 4) ||
            !compat_ptr_ok(stack_arg(r, 5), 4)) {
            g_last_error = 998;
            return 0;
        }
        if (guest_write_u32(r->rdx, 8) != 0 ||
            guest_write_u32(r->r8, 512) != 0 ||
            guest_write_u32(r->r9, 100000) != 0 ||
            guest_write_u32(stack_arg(r, 5), 200000) != 0) {
            g_last_error = 998;
            return 0;
        }
        return 1;
    }
    if (strcmp(fn, "lstrlenA") == 0) {
        return (int64_t)guest_strlen(r->rcx, 4096);
    }
    if (strcmp(fn, "lstrcpyA") == 0) {
        char tmp[256];
        if (guest_copy_in_str(r->rdx, tmp, sizeof(tmp)) != 0) {
            g_last_error = 123;
            return 0;
        }
        if (guest_copy_out_str(r->rcx, tmp, 4096) != 0) {
            g_last_error = 998;
            return 0;
        }
        return (int64_t)r->rcx;
    }
    if (strcmp(fn, "lstrcatA") == 0) {
        char dst[256], src[256];
        size_t dl = guest_strlen(r->rcx, sizeof(dst) - 1);
        if (dl >= sizeof(dst) - 1 ||
            guest_copy_in_str(r->rdx, src, sizeof(src)) != 0) {
            g_last_error = 123;
            return 0;
        }
        for (size_t i = 0; i <= dl; i++) {
            dst[i] = *(const char *)(uintptr_t)(r->rcx + i);
        }
        size_t sl = strlen(src);
        if (dl + sl + 1 > 4096 ||
            !compat_ptr_ok(r->rcx + dl, sl + 1)) {
            g_last_error = 998;
            return 0;
        }
        memcpy((void *)(uintptr_t)(r->rcx + dl), src, sl + 1);
        return (int64_t)r->rcx;
    }
    if (strcmp(fn, "FormatMessageA") == 0) {
        /* FormatMessageA(flags, source, code, lang, buf, size, ...)。
         * buf は 5 番目の引数、size は 6 番目の引数 (スタック)。 */
        uint32_t flags = (uint32_t)r->rcx;
        uint32_t code = (uint32_t)r->r8;
        uint64_t buf = stack_arg(r, 5);
        uint32_t cap = (uint32_t)stack_arg(r, 6);
        (void)flags;
        char msg[64];
        size_t n = 0;
        const char *head = "Unknown error ";
        while (*head != '\0') {
            msg[n++] = *head++;
        }
        char num[12];
        int nn = 0;
        if (code == 0) {
            num[nn++] = '0';
        } else {
            char rev[12];
            int ri = 0;
            uint32_t c = code;
            while (c > 0) {
                rev[ri++] = (char)('0' + (c % 10));
                c /= 10;
            }
            while (ri > 0) {
                num[nn++] = rev[--ri];
            }
        }
        for (int i = 0; i < nn; i++) {
            msg[n++] = num[i];
        }
        msg[n] = '\0';
        if (buf == 0 || cap == 0) {
            return (int64_t)n;
        }
        if (cap < n + 1 || !compat_ptr_ok(buf, n + 1)) {
            g_last_error = 122;
            return 0;
        }
        memcpy((void *)(uintptr_t)buf, msg, n + 1);
        return (int64_t)n;
    }
    return -COMPAT_ENOSYS;
}

/* Win32 呼び出しの振り分け (公開入口)。
 * オーナードロー (段階 14): 同期で完了した API の
 * 戻り際で、描画待ちがあれば戻り値を抱えたまま
 * WM_DRAWITEM の連鎖を始める (連鎖が終わると抱えた
 * 戻り値でゲストへ戻る)。yield 中の API と、連鎖の
 * 配送中 (ゲストが DRAWITEM の処理から呼んだ API)
 * では始めない。
 * コールバックの実行中にゲストが呼んだ API (ネスト
 * した呼び出し) でも始めない: ランナーはコール
 * バックを取り出すときに gui_yield_pending を
 * 落とすので、その旗だけではネストと区別できない。
 * コールスタックが空であることが、ゲストが
 * コールバックの外にいる確実な印である (枠が残って
 * いればコールバックの中)。ネストした呼び出しで
 * 連鎖を始めると、その呼び出しの戻り値が連鎖に
 * 奪われ、DRAWITEM の枠がコールバックの枠の上に
 * 割り込んで戻り先の対応が壊れる (実機検証で
 * 確認した不具合)。コールバック中の描画待ちは、
 * コールバックの戻り際 (pe_wndproc_returned) と
 * ダイアログの配送点で届ける。 */
int64_t pe_win32_dispatch(uint32_t index, compat_regs *r) {
    int64_t out = pe_win32_dispatch_inner(index, r);
    if (!gui_yield_pending && !compat_exit_pending &&
        !g_od_active && !g_cm_active && g_call_len == 0) {
        if (od_measure_start_next((uint64_t)out,
                                  OD_CTX_RET)) {
            return 0; /* yield 中 (段階 16: 項目の測定) */
        }
        if (od_start_next((uint64_t)out, OD_CTX_RET)) {
            return 0; /* yield 中 */
        }
        if (menu_od_start_next((uint64_t)out, OD_CTX_RET)) {
            return 0; /* yield 中 (段階 15) */
        }
    }
    return out;
}
