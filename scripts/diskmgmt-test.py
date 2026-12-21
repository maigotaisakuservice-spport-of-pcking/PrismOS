#!/usr/bin/env python3
"""Disk Management test (110-app program batch 4): the
isolated Disk Management guest renders the shell-side
disk state (real devices, partitions and file usage
from an installed disk image), syncing from the guest
works, and the shell stays alive throughout.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x4 + Right x3 to the
28th tile, Enter.
"""
import importlib.util
import os
import re
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
DISK = os.path.join(ROOT, "build", "prism-disk-boot.img")
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ai = _load("appisolation_test", "appisolation-test.py")


class DiskmgmtFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DiskmgmtFailure(what)
    print("ok:", what)


def open_diskmgmt(b):
    """Open Disk Management from the launcher (tile 28)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(4):
        b.key("down", 0.4)
    for _ in range(3):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Disk Management", 20)
    # The enter hook logs on every open; the session
    # itself only starts once (later opens resume it).
    b.wait_for("diskmgmt: opened, ", 20)


def main():
    os.chdir(ROOT)
    # Installed disk image (64M, boot + data partitions)
    # so the viewer has real state to show and sync has
    # a real target.
    r = subprocess.run(
        [sys.executable,
         os.path.join(HERE, "make-disk.py")],
        capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout, end="")
        print(r.stderr, end="")
        print("DISKMGMT TEST FAILED: make-disk.py failed")
        return 1

    # Attach the disk to the shared Boot harness (CD boot,
    # disk as the system disk) by injecting the drive
    # argument into its QEMU command line.
    real_popen = ai.subprocess.Popen

    def popen_with_disk(args, **kw):
        args = list(args)
        args[1:1] = ["-drive",
                     "file=%s,format=raw,if=ide,index=0,"
                     "media=disk" % DISK]
        return real_popen(args, **kw)

    ai.subprocess.Popen = popen_with_disk
    try:
        b = ai.Boot()
    finally:
        ai.subprocess.Popen = real_popen
    try:
        b.wait_for("prismos> ", 60)
        # Window geometry (same computation as the
        # appisolation test).
        w, h, raw = b.screendump("dm-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        # The shell disk command proves the disk is really
        # attached before the viewer opens.
        out = b.cmd_output("disk")
        check("sectors" in out,
              "shell sees the disk: %r" % out[:120])

        open_diskmgmt(b)
        check(b"guisess: session started for "
              b"app-diskmgmt.elf" in bytes(b.buf) and
              b"diskmgmt: isolated app started" in
              bytes(b.buf),
              "diskmgmt session started")
        # The "opened" line is logged by the enter hook
        # before the guest starts, so it is already in
        # the buffer here. 64M image = 131072 sectors.
        m = re.search(rb"diskmgmt: opened, (\d+) devices, "
                      rb"system (\d+) sectors", bytes(b.buf))
        check(m is not None and int(m.group(1)) >= 1 and
              int(m.group(2)) == 131072,
              "viewer opened with the installed disk: %r"
              % (m.group(0) if m else None))
        time.sleep(1.0)
        w, h, raw = b.screendump("dm-01-list.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "disk management renders devices and detail "
              "(%d px)" % n)

        # Selection keys and refresh keep rendering (only
        # one disk attached, so selection stays put).
        b.key("down", 0.5)
        b.key("up", 0.5)
        b.key("r", 0.5)
        time.sleep(1.0)
        w, h, raw = b.screendump("dm-02-refresh.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "viewer still renders after keys (%d px)" % n)

        # S syncs to the installed disk on the shell side.
        b.key("s", 0.5)
        b.wait_for("diskmgmt: sync ok", 20)
        check(True, "sync from the guest succeeded")

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo DM_ALIVE")
        check("DM_ALIVE" in out,
              "shell alive after disk management: %r"
              % out[:120])

        # Reopening re-enters (enter hook logs again).
        open_diskmgmt(b)
        check(True, "disk management reopened")
        b.key("esc", 1.0)
        time.sleep(1.0)
        print("DISKMGMT TEST PASSED")
        return 0
    except (DiskmgmtFailure, ai.Failure) as exc:
        print("DISKMGMT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
