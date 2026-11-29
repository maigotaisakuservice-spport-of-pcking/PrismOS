#!/usr/bin/env python3
"""PrismOS 互換トラック段階 C5 の検証ゲスト群を作る。

実 MinGW (x86_64-w64-mingw32-gcc / g++) で
  plug.dll + dllhost-pe.exe   (静的インポートの実 DLL)
  dlldyn-pe.exe               (LoadLibrary の実ファイル経路)
  seh-pe.exe                  (__try1 の SEH)
  evilseh-pe.exe              (未処理例外の封じ込め)
  baddll.dll + evildllhost-pe.exe (DllMain のフォルト)
  brokendll.dll + brokendllhost-pe.exe (壊れた再配置)
  wrapdll.dll + wrapdllhost-pe.exe (桁あふれする再配置)
  hugedll.dll + hugedllhost-pe.exe (巨大な再配置)
  cpp-pe.exe                  (C++ 例外の試行)
をビルドし、shell/sample_c5.h へバイト列として
書き出す (生成物はコミットする。手で編集しない)。

brokendll.dll はビルド後に .reloc 先頭ブロックの
ページ RVA を範囲外 (0x7F000000) へ書き換え、
イメージベースも EXE と同じ 0x140000000 にして
再配置が必ず走るようにする。wrapdll.dll は
.reloc を第 1 ブロック大きさ 8・第 2 ブロック
大きさ 0xFFFFFFF8 の 2 ブロック (ディレクトリ
大きさ 16) に書き換える (32 ビット加算の桁あふれ
の回帰用)。hugedll.dll は先頭ブロックの大きさを
0x80000000、ディレクトリの大きさを 0xFFFFFFFF
に書き換える (ファイルをはみ出すブロックの回帰用)。
どちらもイメージベースは EXE と同じ 0x140000000。

各バイナリは最初のシリアル文字列 (印字書式) が
生成バイト列に含まれることを確認してから埋める
(過去の派生事故の再発防止)。

使い方: python3 scripts/build-c5-guest.py
"""
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COMPAT = os.path.join(ROOT, "compat")
BUILD_DIR = os.path.join(ROOT, "build", "compat")
HEADER = os.path.join(ROOT, "shell", "sample_c5.h")
CC = "x86_64-w64-mingw32-gcc"
CXX = "x86_64-w64-mingw32-g++"


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print("FAILED: %s" % " ".join(cmd))
        print(r.stdout)
        print(r.stderr, file=sys.stderr)
        sys.exit(1)


def reloc_dir(data):
    """PE32+ の .reloc ディレクトリ位置を返す。
    戻り値: (opt, ファイル内オフセット, rva, 大きさ)。"""
    e_lfanew = struct.unpack_from("<I", data, 0x3C)[0]
    opt = e_lfanew + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic != 0x20B:
        raise ValueError("not PE32+")
    nsec = struct.unpack_from("<H", data, e_lfanew + 6)[0]
    opt_size = struct.unpack_from("<H", data, e_lfanew + 20)[0]
    reloc_rva, reloc_size = struct.unpack_from(
        "<II", data, opt + 112 + 40)
    if reloc_rva == 0 or reloc_size < 16:
        raise ValueError("no reloc directory")
    sec_off = opt + opt_size
    off = None
    for i in range(nsec):
        s = sec_off + i * 40
        va, vs, ra, rs = struct.unpack_from("<IIII", data,
                                            s + 12)
        if va <= reloc_rva < va + max(vs, rs):
            off = ra + (reloc_rva - va)
            break
    if off is None:
        raise ValueError("reloc RVA not in any section")
    return opt, off, reloc_rva, reloc_size


def corrupt_reloc(data):
    """先頭の再配置ブロックのページ RVA を範囲外へ。"""
    _opt, off, _rva, _size = reloc_dir(data)
    struct.pack_into("<I", data, off, 0x7F000000)
    return data


def corrupt_reloc_wrap(data):
    """再配置を 2 ブロックに書き換える。第 1 ブロックは
    大きさ 8 (項目なし)、第 2 ブロックは大きさ
    0xFFFFFFF8、ディレクトリの大きさは 16。done=8 の
    とき done + block_size が 32 ビットで桁あふれして
    0 になる。"""
    opt, off, _rva, _size = reloc_dir(data)
    page_rva = struct.unpack_from("<I", data, off)[0]
    struct.pack_into("<I", data, opt + 112 + 44, 16)
    struct.pack_into("<II", data, off, page_rva, 8)
    struct.pack_into("<II", data, off + 8, page_rva,
                     0xFFFFFFF8)
    return data


def corrupt_reloc_huge(data):
    """先頭ブロックの大きさを 0x80000000、ディレクトリの
    大きさを 0xFFFFFFFF にする。ブロックはファイルを
    大きくはみ出す。"""
    opt, off, _rva, _size = reloc_dir(data)
    struct.pack_into("<I", data, opt + 112 + 44, 0xFFFFFFFF)
    struct.pack_into("<I", data, off + 4, 0x80000000)
    return data


def main():
    os.makedirs(BUILD_DIR, exist_ok=True)
    plug = os.path.join(BUILD_DIR, "plug.dll")
    run([CC, "-O0", "-s", "-shared", "-o", plug,
         os.path.join(COMPAT, "plug.c")])
    baddll = os.path.join(BUILD_DIR, "baddll.dll")
    run([CC, "-O0", "-s", "-shared", "-o", baddll,
         os.path.join(COMPAT, "baddll.c")])
    broken = os.path.join(BUILD_DIR, "brokendll.dll")
    run([CC, "-O0", "-s", "-shared",
         "-Wl,--image-base,0x140000000", "-o", broken,
         os.path.join(COMPAT, "brokendll.c")])
    guests = []  # (symbol, marker, path)

    def add(symbol, marker, path):
        guests.append((symbol, marker, path))

    add("plug_dll", b"plug_attach_seen", plug)
    dllhost = os.path.join(BUILD_DIR, "dllhost-pe.exe")
    run([CC, "-O0", "-s", "-o", dllhost,
         os.path.join(COMPAT, "dllhost.c"), plug])
    add("dllhost_pe", b"dllhost: add=%d", dllhost)
    dlldyn = os.path.join(BUILD_DIR, "dlldyn-pe.exe")
    run([CC, "-O0", "-s", "-o", dlldyn,
         os.path.join(COMPAT, "dlldyn.c")])
    add("dlldyn_pe", b"dlldyn: load=%s", dlldyn)
    seh = os.path.join(BUILD_DIR, "seh-pe.exe")
    run([CC, "-O0", "-s", "-o", seh,
         os.path.join(COMPAT, "seh_guest.c"),
         os.path.join(COMPAT, "seh_guest2.c")])
    add("seh_pe", b"seh: filter code=0x%lx", seh)
    evilseh = os.path.join(BUILD_DIR, "evilseh-pe.exe")
    run([CC, "-O0", "-s", "-o", evilseh,
         os.path.join(COMPAT, "evilseh.c")])
    add("evilseh_pe", b"evilseh: filter says search",
        evilseh)
    add("baddll_dll", b"bad_fn", baddll)
    evildllhost = os.path.join(BUILD_DIR,
                               "evildllhost-pe.exe")
    run([CC, "-O0", "-s", "-o", evildllhost,
         os.path.join(COMPAT, "evildllhost.c"), baddll])
    add("evildllhost_pe", b"evildllhost: MUST NOT PRINT",
        evildllhost)
    with open(broken, "rb") as f:
        bdata = bytearray(f.read())
    bdata = corrupt_reloc(bdata)
    with open(broken, "wb") as f:
        f.write(bdata)
    add("brokendll_dll", b"broken_fn", broken)
    brokenhost = os.path.join(BUILD_DIR,
                              "brokendllhost-pe.exe")
    run([CC, "-O0", "-s", "-o", brokenhost,
         os.path.join(COMPAT, "brokendllhost.c"), broken])
    add("brokendllhost_pe",
        b"brokendllhost: MUST NOT PRINT", brokenhost)
    wrap = os.path.join(BUILD_DIR, "wrapdll.dll")
    run([CC, "-O0", "-s", "-shared",
         "-Wl,--image-base,0x140000000", "-o", wrap,
         os.path.join(COMPAT, "wrapdll.c")])
    with open(wrap, "rb") as f:
        wdata = bytearray(f.read())
    wdata = corrupt_reloc_wrap(wdata)
    with open(wrap, "wb") as f:
        f.write(wdata)
    add("wrapdll_dll", b"wrap_fn", wrap)
    wraphost = os.path.join(BUILD_DIR,
                            "wrapdllhost-pe.exe")
    run([CC, "-O0", "-s", "-o", wraphost,
         os.path.join(COMPAT, "wrapdllhost.c"), wrap])
    add("wrapdllhost_pe",
        b"wrapdllhost: MUST NOT PRINT", wraphost)
    huge = os.path.join(BUILD_DIR, "hugedll.dll")
    run([CC, "-O0", "-s", "-shared",
         "-Wl,--image-base,0x140000000", "-o", huge,
         os.path.join(COMPAT, "hugedll.c")])
    with open(huge, "rb") as f:
        hdata = bytearray(f.read())
    hdata = corrupt_reloc_huge(hdata)
    with open(huge, "wb") as f:
        f.write(hdata)
    add("hugedll_dll", b"huge_fn", huge)
    hugehost = os.path.join(BUILD_DIR,
                            "hugedllhost-pe.exe")
    run([CC, "-O0", "-s", "-o", hugehost,
         os.path.join(COMPAT, "hugedllhost.c"), huge])
    add("hugedllhost_pe",
        b"hugedllhost: MUST NOT PRINT", hugehost)
    cpp = os.path.join(BUILD_DIR, "cpp-pe.exe")
    run([CXX, "-O0", "-s", "-static-libgcc", "-static-libstdc++",
         "-o", cpp, os.path.join(COMPAT, "cpp_guest.cpp")])
    add("cpp_pe", b"cpp: caught %d", cpp)

    lines = []
    lines.append("/* Generated by scripts/build-c5-guest.py. "
                 "Do not edit by hand; regenerate. */")
    lines.append("#ifndef PRISM_SAMPLE_C5_H")
    lines.append("#define PRISM_SAMPLE_C5_H")
    lines.append("")
    lines.append("#include <stddef.h>")
    lines.append("#include <stdint.h>")
    lines.append("")
    for symbol, marker, path in guests:
        with open(path, "rb") as f:
            data = f.read()
        if marker not in data:
            print("FAILED: %s does not contain marker %r"
                  % (path, marker))
            return 1
        lines.append("static const uint8_t "
                     "compat_guest_%s[] = {" % symbol)
        for i in range(0, len(data), 16):
            chunk = data[i:i + 16]
            lines.append("    " + ", ".join(
                "0x%02x" % b for b in chunk) + ",")
        lines.append("};")
        lines.append("static const size_t "
                     "compat_guest_%s_len = %d;"
                     % (symbol, len(data)))
        lines.append("")
        print("built %s: %d bytes"
              % (os.path.basename(path), len(data)))
    lines.append("#endif /* PRISM_SAMPLE_C5_H */")
    lines.append("")
    with open(HEADER, "w") as f:
        f.write("\n".join(lines))
    print("wrote %s" % HEADER)
    return 0


if __name__ == "__main__":
    sys.exit(main())
