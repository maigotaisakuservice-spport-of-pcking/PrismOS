#!/usr/bin/env python3
"""PrismOS 分離アプリ (GUI セッション用ゲスト) を作る。

apps/*.c をホストの gcc で静的・nostdlib に組み立て、ELF64
にして C のバイト列として書き出す。生成物は 1 ファイルが
大きくなりすぎないよう shell/sample_appguests_part<N>.h に
分割し、shell/sample_appguests.h はそれらを include する
薄いファイルにする。VFS の組み込みファイルとしてカーネルに
入り、デスクトップが対象アプリを開くときにセッションとして
起動する。

ゲストは SSE/MMX/x87 を使わない (-mno-*)。カーネルが
CR4.OSFXSR を前提にしていないためで、互換ゲストと同じ
制約。リンクは -static -no-pie で ET_EXEC にする (動的
リンクはセッションでは未対応)。

使い方:
    python3 scripts/build-app-guests.py
        apps/ を build/appguests/ に組み立て、
        shell/sample_appguests_part<N>.h と
        shell/sample_appguests.h を書き出す。

生成物はコミットする (shell/sample_compat.h と同じ扱い)。
手で編集しないこと。再生成するときはこのスクリプトを使う。
"""

import glob
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
APPS_DIR = os.path.join(ROOT, "apps")
BUILD_DIR = os.path.join(ROOT, "build", "appguests")
SHELL_DIR = os.path.join(ROOT, "shell")
HEADER = os.path.join(SHELL_DIR, "sample_appguests.h")
PART_PATTERN = os.path.join(SHELL_DIR, "sample_appguests_part*.h")
# 分割ヘッダ 1 件あたりの上限 (バイト)。転送やレビューの
# 単位として扱いやすい大きさに収める。
PART_LIMIT = 4000000

# (ファイル名, ソース, C の配列名)
GUESTS = [
    ("app-clock.elf", "app-clock.c", "app_guest_clock"),
    ("app-calendar.elf", "app-calendar.c", "app_guest_calendar"),
    ("app-paint.elf", "app-paint.c", "app_guest_paint"),
    ("app-contacts.elf", "app-contacts.c", "app_guest_contacts"),
    ("app-photos.elf", "app-photos.c", "app_guest_photos"),
    ("app-music.elf", "app-music.c", "app_guest_music"),
    ("app-notif.elf", "app-notif.c", "app_guest_notif"),
    ("app-recorder.elf", "app-recorder.c", "app_guest_recorder"),
    ("app-camera.elf", "app-camera.c", "app_guest_camera"),
    ("app-video.elf", "app-video.c", "app_guest_video"),
    ("app-cards.elf", "app-cards.c", "app_guest_cards"),
    ("app-sheet.elf", "app-sheet.c", "app_guest_sheet"),
    ("app-slides.elf", "app-slides.c", "app_guest_slides"),
    ("app-shooter.elf", "app-shooter.c", "app_guest_shooter"),
    ("app-files.elf", "app-files.c", "app_guest_files"),
    ("app-notes.elf", "app-notes.c", "app_guest_notes"),
    ("app-editor.elf", "app-editor.c", "app_guest_editor"),
    ("app-docs.elf", "app-docs.c", "app_guest_docs"),
    ("app-store.elf", "app-store.c", "app_guest_store"),
    ("app-mail.elf", "app-mail.c", "app_guest_mail"),
    ("app-settings.elf", "app-settings.c", "app_guest_settings"),
    ("app-browser.elf", "app-browser.c", "app_guest_browser"),
    ("app-terminal.elf", "app-terminal.c", "app_guest_terminal"),
    ("app-installer.elf", "app-installer.c", "app_guest_installer"),
    ("app-policy.elf", "app-policy.c", "app_guest_policy"),
    ("app-taskmgr.elf", "app-taskmgr.c", "app_guest_taskmgr"),
    ("app-auditview.elf", "app-auditview.c",
     "app_guest_auditview"),
    ("app-diskmgmt.elf", "app-diskmgmt.c",
     "app_guest_diskmgmt"),
    ("app-devmgr.elf", "app-devmgr.c",
     "app_guest_devmgr"),
    ("app-perfmon.elf", "app-perfmon.c",
     "app_guest_perfmon"),
    ("app-prismsec.elf", "app-prismsec.c",
     "app_guest_prismsec"),
    ("app-calculator.elf", "app-calculator.c",
     "app_guest_calculator"),
    ("app-backup.elf", "app-backup.c",
     "app_guest_backup"),
    ("app-prismv.elf", "app-prismv.c",
     "app_guest_prismv"),
    ("app-archive.elf", "app-archive.c",
     "app_guest_archive"),
    ("app-todo.elf", "app-todo.c", "app_guest_todo"),
    ("app-timetracker.elf", "app-timetracker.c",
     "app_guest_timetracker"),
    ("app-gantt.elf", "app-gantt.c", "app_guest_gantt"),
    ("app-mindmap.elf", "app-mindmap.c",
     "app_guest_mindmap"),
    ("app-diagram.elf", "app-diagram.c",
     "app_guest_diagram"),
    ("app-bizcard.elf", "app-bizcard.c",
     "app_guest_bizcard"),
    ("app-invoice.elf", "app-invoice.c",
     "app_guest_invoice"),
    ("app-pdfview.elf", "app-pdfview.c",
     "app_guest_pdfview"),
    ("app-pdfedit.elf", "app-pdfedit.c",
     "app_guest_pdfedit"),
    ("app-codeedit.elf", "app-codeedit.c",
     "app_guest_codeedit"),
    ("app-regex.elf", "app-regex.c",
     "app_guest_regex"),
    ("app-jsonxml.elf", "app-jsonxml.c",
     "app_guest_jsonxml"),
    ("app-hexedit.elf", "app-hexedit.c",
     "app_guest_hexedit"),
    ("app-diffview.elf", "app-diffview.c",
     "app_guest_diffview"),
    ("app-encode.elf", "app-encode.c",
     "app_guest_encode"),
    ("app-apiclient.elf", "app-apiclient.c",
     "app_guest_apiclient"),
    ("app-dbbrowser.elf", "app-dbbrowser.c",
     "app_guest_dbbrowser"),
    ("app-gitclient.elf", "app-gitclient.c",
     "app_guest_gitclient"),
    ("app-pcapview.elf", "app-pcapview.c",
     "app_guest_pcapview"),
    ("app-startup.elf", "app-startup.c",
     "app_guest_startup"),
    ("app-uninstaller.elf", "app-uninstaller.c",
     "app_guest_uninstaller"),
    ("app-diskusage.elf", "app-diskusage.c",
     "app_guest_diskusage"),
    ("app-filesearch.elf", "app-filesearch.c",
     "app_guest_filesearch"),
    ("app-dupfinder.elf", "app-dupfinder.c",
     "app_guest_dupfinder"),
    ("app-shredder.elf", "app-shredder.c",
     "app_guest_shredder"),
    ("app-sysinfo.elf", "app-sysinfo.c",
     "app_guest_sysinfo"),
    ("app-fontmgr.elf", "app-fontmgr.c",
     "app_guest_fontmgr"),
    ("app-scheduler.elf", "app-scheduler.c",
     "app_guest_scheduler"),
    ("app-cliphist.elf", "app-cliphist.c",
     "app_guest_cliphist"),
    ("app-vault.elf", "app-vault.c",
     "app_guest_vault"),
    ("app-pwgen.elf", "app-pwgen.c",
     "app_guest_pwgen"),
    ("app-filecrypt.elf", "app-filecrypt.c",
     "app_guest_filecrypt"),
    ("app-totpapp.elf", "app-totpapp.c",
     "app_guest_totpapp"),
    ("app-certmgr.elf", "app-certmgr.c",
     "app_guest_certmgr"),
    ("app-firewall.elf", "app-firewall.c",
     "app_guest_firewall"),
    ("app-seccheck.elf", "app-seccheck.c",
     "app_guest_seccheck"),
    ("app-usbkey.elf", "app-usbkey.c",
     "app_guest_usbkey"),
    ("app-auditreport.elf", "app-auditreport.c",
     "app_guest_auditreport"),
    ("app-secnotes.elf", "app-secnotes.c",
     "app_guest_secnotes"),
    ("app-vnc.elf", "app-vnc.c",
     "app_guest_vnc"),
    ("app-ftp.elf", "app-ftp.c",
     "app_guest_ftp"),
    ("app-speed.elf", "app-speed.c",
     "app_guest_speed"),
    ("app-portscan.elf", "app-portscan.c",
     "app_guest_portscan"),
    ("app-dnslook.elf", "app-dnslook.c",
     "app_guest_dnslook"),
    ("app-wol.elf", "app-wol.c",
     "app_guest_wol"),
    ("app-share.elf", "app-share.c",
     "app_guest_share"),
    ("app-traffic.elf", "app-traffic.c",
     "app_guest_traffic"),
    ("app-download.elf", "app-download.c",
     "app_guest_download"),
    ("app-connlist.elf", "app-connlist.c",
     "app_guest_connlist"),
    ("app-videdit.elf", "app-videdit.c",
     "app_guest_videdit"),
    ("app-audedit.elf", "app-audedit.c",
     "app_guest_audedit"),
    ("app-screc.elf", "app-screc.c",
     "app_guest_screc"),
    ("app-shotedit.elf", "app-shotedit.c",
     "app_guest_shotedit"),
    ("app-imgconv.elf", "app-imgconv.c",
     "app_guest_imgconv"),
    ("app-imgshrink.elf", "app-imgshrink.c",
     "app_guest_imgshrink"),
    ("app-photoedit.elf", "app-photoedit.c",
     "app_guest_photoedit"),
    ("app-tagedit.elf", "app-tagedit.c",
     "app_guest_tagedit"),
    ("app-podcast.elf", "app-podcast.c",
     "app_guest_podcast"),
    ("app-medialib.elf", "app-medialib.c",
     "app_guest_medialib"),
    ("app-svgedit.elf", "app-svgedit.c",
     "app_guest_svgedit"),
    ("app-pixeledit.elf", "app-pixeledit.c",
     "app_guest_pixeledit"),
    ("app-palette.elf", "app-palette.c",
     "app_guest_palette"),
    ("app-watermark.elf", "app-watermark.c",
     "app_guest_watermark"),
    ("app-mosaic.elf", "app-mosaic.c",
     "app_guest_mosaic"),
    ("app-gifanim.elf", "app-gifanim.c",
     "app_guest_gifanim"),
    ("app-qrcode.elf", "app-qrcode.c",
     "app_guest_qrcode"),
    ("app-barcode.elf", "app-barcode.c",
     "app_guest_barcode"),
    ("app-model3d.elf", "app-model3d.c",
     "app_guest_model3d"),
    ("app-colorpick.elf", "app-colorpick.c",
     "app_guest_colorpick"),
    ("app-dict.elf", "app-dict.c",
     "app_guest_dict"),
    ("app-flashcard.elf", "app-flashcard.c",
     "app_guest_flashcard"),
    ("app-srs.elf", "app-srs.c",
     "app_guest_srs"),
    ("app-funcgraph.elf", "app-funcgraph.c",
     "app_guest_funcgraph"),
    ("app-unitconv.elf", "app-unitconv.c",
     "app_guest_unitconv"),
    ("app-ptable.elf", "app-ptable.c",
     "app_guest_ptable"),
    ("app-worldmap.elf", "app-worldmap.c",
     "app_guest_worldmap"),
    ("app-typing.elf", "app-typing.c",
     "app_guest_typing"),
    ("app-proglearn.elf", "app-proglearn.c",
     "app_guest_proglearn"),
    ("app-books.elf", "app-books.c",
     "app_guest_books"),
    ("app-reader.elf", "app-reader.c",
     "app_guest_reader"),
    ("app-magnify.elf", "app-magnify.c",
     "app_guest_magnify"),
    ("app-oskapp.elf", "app-oskapp.c",
     "app_guest_oskapp"),
    ("app-transcribe.elf", "app-transcribe.c",
     "app_guest_transcribe"),
    ("app-keyremap.elf", "app-keyremap.c",
     "app_guest_keyremap"),
    ("app-cvdsim.elf", "app-cvdsim.c",
     "app_guest_cvdsim"),
    ("app-pointer.elf", "app-pointer.c",
     "app_guest_pointer"),
    ("app-braille.elf", "app-braille.c",
     "app_guest_braille"),
    ("app-captions.elf", "app-captions.c",
     "app_guest_captions"),
    ("app-gesture.elf", "app-gesture.c",
     "app_guest_gesture"),
    ("app-kakeibo.elf", "app-kakeibo.c",
     "app_guest_kakeibo"),
    ("app-health.elf", "app-health.c",
     "app_guest_health"),
    ("app-recipe.elf", "app-recipe.c",
     "app_guest_recipe"),
    ("app-weather.elf", "app-weather.c",
     "app_guest_weather"),
    ("app-offmap.elf", "app-offmap.c",
     "app_guest_offmap"),
    ("app-worldclock.elf", "app-worldclock.c",
     "app_guest_worldclock"),
    ("app-pomodoro.elf", "app-pomodoro.c",
     "app_guest_pomodoro"),
    ("app-roulette.elf", "app-roulette.c",
     "app_guest_roulette"),
    ("app-epub.elf", "app-epub.c",
     "app_guest_epub"),
    ("app-boardgames.elf", "app-boardgames.c",
     "app_guest_boardgames"),
    ("app-crash.elf", "app-crash.c", "app_guest_crash"),
]

MAX_FILE_SIZE = 256 * 1024  # VFS の上限 (4MB) より小さく保つ

CFLAGS = [
    "gcc", "-std=c11", "-Wall", "-Wextra", "-O2",
    "-nostdlib", "-static", "-no-pie", "-fno-pie", "-fno-builtin",
    "-fno-stack-protector", "-mno-sse", "-mno-mmx",
    "-mno-80387", "-mno-red-zone", "-march=x86-64",
    "-I", APPS_DIR,
    "-Wl,-e,_start", "-Wl,--build-id=none",
]


def build_one(name, src, out_elf):
    src_path = os.path.join(APPS_DIR, src)
    lib_path = os.path.join(APPS_DIR, "guilib.c")
    cmd = CFLAGS + ["-o", out_elf, lib_path, src_path]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print("FAILED: %s" % " ".join(cmd))
        print(r.stdout)
        print(r.stderr, file=sys.stderr)
        return None
    with open(out_elf, "rb") as f:
        data = f.read()
    if len(data) > MAX_FILE_SIZE:
        print("FAILED: %s is %d bytes (over the %d limit)"
              % (name, len(data), MAX_FILE_SIZE))
        return None
    print("built %s: %d bytes" % (name, len(data)))
    return data


def guest_block(data, arr):
    lines = []
    lines.append("static const unsigned char %s[] = {" % arr)
    for i in range(0, len(data), 12):
        chunk = ", ".join("0x%02x" % b
                          for b in data[i:i + 12])
        lines.append("    %s," % chunk)
    lines.append("};")
    lines.append("static const size_t %s_len = "
                 "sizeof(%s);" % (arr, arr))
    lines.append("")
    return "\n".join(lines) + "\n"


def emit_header(guests):
    # ゲスト単位で分割ヘッダへ詰める (1 ゲストは割らない)。
    parts = []
    current = []
    current_size = 0
    for name, data, arr in guests:
        block = guest_block(data, arr)
        if current and current_size + len(block) > PART_LIMIT:
            parts.append(current)
            current = []
            current_size = 0
        current.append(block)
        current_size += len(block)
    if current:
        parts.append(current)

    written = []
    for index, blocks in enumerate(parts, 1):
        part_name = "sample_appguests_part%d.h" % index
        guard = "PRISM_SAMPLE_APPGUESTS_PART%d_H" % index
        lines = []
        lines.append("/* Generated by "
                     "scripts/build-app-guests.py. "
                     "Do not edit by hand; regenerate. */")
        lines.append("#ifndef %s" % guard)
        lines.append("#define %s" % guard)
        lines.append("")
        lines.append("#include <stddef.h>")
        lines.append("")
        text = "\n".join(lines) + "\n" + "".join(blocks)
        text += "#endif /* %s */\n" % guard
        path = os.path.join(SHELL_DIR, part_name)
        with open(path, "w") as f:
            f.write(text)
        written.append(path)
        print("wrote %s (%d bytes)" % (path, len(text)))

    # 前回より分割数が減った場合に残る古い分割ヘッダを消す。
    for stale in glob.glob(PART_PATTERN):
        if stale not in written:
            os.remove(stale)
            print("removed stale %s" % stale)

    lines = []
    lines.append("/* Generated by scripts/build-app-guests.py. "
                 "Do not edit by hand; regenerate. */")
    lines.append("#ifndef PRISM_SAMPLE_APPGUESTS_H")
    lines.append("#define PRISM_SAMPLE_APPGUESTS_H")
    lines.append("")
    for index in range(1, len(parts) + 1):
        lines.append('#include "sample_appguests_part%d.h"'
                     % index)
    lines.append("")
    lines.append("#endif /* PRISM_SAMPLE_APPGUESTS_H */")
    lines.append("")
    with open(HEADER, "w") as f:
        f.write("\n".join(lines))
    print("wrote %s" % HEADER)


def main():
    os.makedirs(BUILD_DIR, exist_ok=True)
    built = []
    for name, src, arr in GUESTS:
        out_elf = os.path.join(BUILD_DIR, name)
        data = build_one(name, src, out_elf)
        if data is None:
            return 1
        built.append((name, data, arr))
    emit_header(built)
    return 0


if __name__ == "__main__":
    sys.exit(main())
