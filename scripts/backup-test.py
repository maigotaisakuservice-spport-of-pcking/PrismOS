#!/usr/bin/env python3
"""Backup test (110-app program batch 9): the isolated
Backup guest (delegated, admin only) creates a real ZIP
archive of the user files, and restoring it after the
file is changed brings the original content back.
Deleting the archive removes it for real.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x5 + Right x2 to the
33rd tile, Enter.
"""
import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ai = _load("appisolation_test", "appisolation-test.py")


class BackupFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise BackupFailure(what)
    print("ok:", what)


def open_backup(b):
    """Open Backup from the launcher (tile 33)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(5):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Backup", 20)
    # The enter hook logs on every open; the session
    # itself only starts once (later opens resume it).
    b.wait_for("backup: opened", 20)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        w, h, raw = b.screendump("bk-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x
        cy0 = win_y + 32

        # A user file with known content.
        b.send("echo ORIGINAL-CONTENT-123 > bkdata.txt")
        b.wait_for("wrote", 20)
        out = b.cmd_output("cat bkdata.txt")
        check("ORIGINAL-CONTENT-123" in out,
              "user file created: %r" % out[:120])

        open_backup(b)
        check(b"guisess: session started for "
              b"app-backup.elf" in bytes(b.buf) and
              b"backup: isolated app started" in
              bytes(b.buf),
              "backup session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("bk-01-open.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "backup renders list and buttons (%d px)" % n)

        # Create the archive.
        b.key("c", 1.0)
        b.wait_for("backup: created backup-", 30)
        check(True, "archive created")

        # Change the file, then restore.
        b.key("esc", 1.0)
        b.send("echo CHANGED-CONTENT-999 > bkdata.txt")
        b.wait_for("wrote", 20)
        out = b.cmd_output("cat bkdata.txt")
        check("CHANGED-CONTENT-999" in out,
              "file changed after backup: %r" % out[:120])

        open_backup(b)
        b.key("r", 0.8)
        b.key("ret", 1.0)
        b.wait_for("backup: restored backup-", 30)
        check(True, "archive restored")

        b.key("esc", 1.0)
        out = b.cmd_output("cat bkdata.txt")
        check("ORIGINAL-CONTENT-123" in out and
              "CHANGED" not in out,
              "original content is back: %r" % out[:120])

        # The archive itself is listed by ls.
        out = b.cmd_output("ls")
        check("backup-" in out and ".zip" in out,
              "archive visible in ls")

        # Delete it for real.
        open_backup(b)
        b.key("d", 0.8)
        b.key("ret", 1.0)
        b.wait_for("backup: deleted backup-", 30)
        check(True, "archive deleted")
        b.key("esc", 1.0)
        out = b.cmd_output("ls")
        check("backup-" not in out,
              "archive gone from ls")
        out = b.cmd_output("echo BK_ALIVE")
        check("BK_ALIVE" in out,
              "shell alive after backup: %r" % out[:120])
        time.sleep(1.0)
        print("BACKUP TEST PASSED")
        return 0
    except (BackupFailure, ai.Failure) as exc:
        print("BACKUP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
