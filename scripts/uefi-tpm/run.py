#!/usr/bin/env python3
"""既存 QEMU テストを UEFI (OVMF) + TPM 2.0 (swtpm) 構成で回す。

使い方:
  python3 scripts/uefi-tpm/run.py boot-test desktop-test ...
  python3 scripts/uefi-tpm/run.py --all-x86 [--timeout 秒]

仕組み: scripts/uefi-tpm/qemu-system-x86_64 (shim) を PATH の
先頭に置き、make の QEMU11_BIN 上書きで Makefile の PATH
前置を無効化する。shim が OVMF と TPM デバイスを追加して
実 QEMU (qemu11 優先) を起動する。

前提パッケージ: swtpm, swtpm-tools, ovmf
  sudo apt-get -o DPkg::Lock::Timeout=600 install -y swtpm swtpm-tools ovmf
(VM 置換で消えるため、定期実行のたびに存在確認すること)
"""

import argparse
import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(
    os.path.abspath(__file__))))
SHIM_DIR = os.path.join(ROOT, "scripts", "uefi-tpm")
WORK = os.path.join(ROOT, "build", "uefi-tpm")
TEMPLATE = os.path.join(WORK, "tpm-template")
LOGDIR = os.path.join(WORK, "logs")

# --all-x86 で回す対象。除外理由:
#   arm-*      : aarch64 用で shim の対象外
#   *32-test   : 32 ビット版。64 ビット UEFI 環境の対象外
#   soak-test  : 30 分の長時間テスト。定期確認では別枠
ALL_X86 = [
    "boot-test", "desktop-test", "virtio-gpu-test", "settings-gui-test",
    "wifi-gui-test", "files-gui-test", "ime-apps-test", "mail-setup-test",
    "policy-test", "taskmgr-test", "auditviewer-test",
    "diskmgmt-test", "devmgr-test", "perfmon-test",
    "security-app-test", "calculator-test", "backup-test",
    "prismv-test", "archive-test", "todo-test",
    "timetracker-test", "gantt-test", "mindmap-test",
    "diagram-test", "bizcard-test", "invoice-test",
    "pdfviewer-test", "pdfeditor-test", "codeeditor-test",
    "regex-test", "jsonxml-test", "hexeditor-test",
    "diffviewer-test", "encode-test", "apiclient-test",
    "dbbrowser-test", "gitclient-test", "pcapview-test", "startup-test", "uninstaller-test", "diskusage-test", "filesearch-test", "dupfinder-test", "shredder-test", "sysinfo-test", "fontmgr-test", "scheduler-test", "cliphist-test", "vault-test", "pwgen-test", "filecrypt-test", "totpapp-test", "certmgr-test", "firewall-test", "seccheck-test", "usbkey-test", "auditreport-test", "secnotes-test", "vnc-test", "ftp-test", "speed-test", "portscan-test", "dnslook-test", "wol-test", "share-test", "traffic-test", "download-test", "connlist-test", "videdit-test", "audedit-test", "screc-test", "shotedit-test", "imgconv-test", "imgshrink-test", "photoedit-test",
    "tagedit-test", "podcast-test", "medialib-test", "svgedit-test", "pixeledit-test", "palette-test", "watermark-test", "mosaic-test", "gifanim-test", "qrcode-test", "barcode-test", "model3d-test", "colorpick-test", "dict-test", "flash-test", "srs-test", "funcgraph-test", "unitconv-test", "ptable-test", "worldmap-test", "typing-test", "proglearn-test", "books-test", "reader-test", "magnify-test", "oskapp-test", "transcribe-test", "keyremap-test", "cvdsim-test", "pointer-test", "braille-test", "captions-test", "gesture-test", "kakeibo-test", "health-test", "recipe-test", "weather-test", "offmap-test", "worldclock-test", "pomodoro-test", "roulette-test", "epub-test", "boardgames-test", "launcher-scroll-test", "clock-gui-test", "undo-test", "notif-test",
    "widgets-test", "admin-gui-test", "apps-mgmt-test", "drag-test",
    "settings-mouse-test", "wallpaper-test", "power-menu-test",
    "music-test", "video-audio-test", "recovery-test", "update-test",
    "kernel-update-test", "clock-test", "ping-test", "ping6-test",
    "tcp6-test", "appguard-test", "appisolation-test",
    "users-rewrap-test", "dock-drop-test", "admin-destructive-test",
    "s3-mouse-test", "store-test", "serve-test", "serve2-test",
    "mail-test", "security-test", "compat-test", "pq-test", "bio-test",
    "driver-test", "driver-install-test", "install-test",
    "installer-test", "login-test", "fde-test", "crypto-test",
    "net-test", "nvme-test", "ehci-test", "xhci-test", "a11y-test",
    "boot-anim-test", "smp-test", "hda-test", "hda-record-test",
    "sdhci-test", "power-test", "browser-test", "tablet-test",
    "res-test", "hub-test", "disk-boot-test", "live-usb-test",
    "vm-test", "dualboot-test", "hda-cap-test", "wifi-test",
    "diskfs-test", "screenshot-test",
]


def check_prereqs():
    missing = []
    for cmd in ("swtpm", "swtpm_setup"):
        if not shutil.which(cmd):
            missing.append(cmd)
    for path in ("/usr/share/OVMF/OVMF_CODE_4M.fd",
                 "/usr/share/OVMF/OVMF_VARS_4M.fd"):
        if not os.path.exists(path):
            missing.append(path)
    if missing:
        sys.stderr.write(
            "不足: %s\n"
            "  sudo apt-get -o DPkg::Lock::Timeout=600 install -y "
            "swtpm swtpm-tools ovmf\n" % ", ".join(missing))
        return False
    return True


def ensure_template():
    if os.path.exists(os.path.join(TEMPLATE, "tpm2-00.permall")):
        return True
    os.makedirs(WORK, exist_ok=True)
    shutil.rmtree(TEMPLATE, ignore_errors=True)
    os.makedirs(TEMPLATE)
    r = subprocess.run(
        ["swtpm_setup", "--tpmstate", TEMPLATE, "--tpm2",
         "--createek", "--decryption", "--create-ek-cert",
         "--create-platform-cert", "--lock-nvram"],
        capture_output=True, text=True)
    if r.returncode != 0:
        sys.stderr.write("swtpm_setup failed:\n" + r.stdout + r.stderr)
        return False
    lock = os.path.join(TEMPLATE, ".lock")
    if os.path.exists(lock):
        os.unlink(lock)
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("targets", nargs="*")
    ap.add_argument("--all-x86", action="store_true")
    ap.add_argument("--timeout", type=int, default=1800,
                    help="1 テストあたりの上限秒 (既定 1800)")
    a = ap.parse_args()
    targets = ALL_X86 if a.all_x86 else a.targets
    if not targets:
        ap.error("対象テストを指定するか --all-x86 を付けること")
    if not check_prereqs() or not ensure_template():
        return 1

    real_qemu = os.path.expanduser(
        "~/workspace/qemu11/bin/qemu-system-x86_64")
    if not os.path.exists(real_qemu):
        real_qemu = "/usr/bin/qemu-system-x86_64"

    env = dict(os.environ)
    env.pop("PYTHONNOUSERSITE", None)
    env["PATH"] = SHIM_DIR + os.pathsep + env["PATH"]
    env["PRISMOS_REAL_QEMU"] = real_qemu
    env["PRISMOS_TPM_TEMPLATE"] = TEMPLATE
    env["PRISMOS_UEFI_TPM_LOGDIR"] = LOGDIR

    results = []
    for t in targets:
        print("=== %s ===" % t, flush=True)
        t0 = time.time()
        try:
            r = subprocess.run(
                ["make", t, "QEMU11_BIN=/nonexistent-uefi-tpm"],
                cwd=ROOT, env=env, timeout=a.timeout)
            rc = r.returncode
        except subprocess.TimeoutExpired:
            rc = -1
            print("%s: TIMEOUT (%ds)" % (t, a.timeout), flush=True)
        dt = time.time() - t0
        results.append((t, rc, dt))
        print("--- %s: %s (%.0fs) ---" % (
            t, "PASS" if rc == 0 else "FAIL rc=%d" % rc, dt), flush=True)

    print("\n===== summary (UEFI+TPM) =====")
    npass = 0
    for t, rc, dt in results:
        print("%-24s %s %.0fs" % (t, "PASS" if rc == 0 else "FAIL", dt))
        npass += rc == 0
    print("%d/%d passed" % (npass, len(results)))
    return 0 if npass == len(results) else 1


if __name__ == "__main__":
    sys.exit(main())
