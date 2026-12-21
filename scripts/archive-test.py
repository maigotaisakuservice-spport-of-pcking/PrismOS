#!/usr/bin/env python3
"""Archive Manager test (110-app program batch 11): the
isolated Archive Manager guest (delegated, not admin
only) creates a real ZIP archive from selected user
files, lists its entries, previews a text entry, and
extracts everything without overwriting: the file that
already exists comes back under a renamed name with
the original content.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x5 + Right x4 to the
35th tile, Enter.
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


class ArchiveFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise ArchiveFailure(what)
    print("ok:", what)


def open_archive(b):
    """Open Archive Manager from the launcher (tile 35)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(5):
        b.key("down", 0.4)
    for _ in range(4):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Archive Manager", 20)
    # The enter hook logs on every open; the session
    # itself only starts once (later opens resume it).
    b.wait_for("archive: opened", 20)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        w, h, raw = b.screendump("ar-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x
        cy0 = win_y + 32

        # A user file with known content. The name sorts
        # first among the selectable user files, so it is
        # the first entry of the created archive too.
        b.send("echo ARCHIVE-CONTENT-456 > aaa-ardata.txt")
        b.wait_for("wrote", 20)
        out = b.cmd_output("cat aaa-ardata.txt")
        check("ARCHIVE-CONTENT-456" in out,
              "user file created: %r" % out[:120])

        open_archive(b)
        check(b"guisess: session started for "
              b"app-archive.elf" in bytes(b.buf) and
              b"archive: isolated app started" in
              bytes(b.buf),
              "archive session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("ar-01-open.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "archive renders list and buttons (%d px)" % n)

        # Create: picker, select all, Enter.
        b.key("c", 0.8)
        time.sleep(0.5)
        w, h, raw = b.screendump("ar-02-picker.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "archive renders the file picker (%d px)" % n)
        b.key("a", 0.8)
        b.key("ret", 1.0)
        b.wait_for("archive: created archive-", 30)
        check(True, "archive created")

        # Open the new archive (selected after create)
        # and preview the first entry.
        b.key("ret", 0.8)
        b.wait_for("archive: opened zip archive-", 20)
        check(True, "archive entries listed")
        time.sleep(0.5)
        w, h, raw = b.screendump("ar-03-entries.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "archive renders entries (%d px)" % n)
        b.key("p", 0.8)
        b.wait_for("archive: preview aaa-ardata.txt", 20)
        check(True, "text entry previewed")
        time.sleep(0.5)
        w, h, raw = b.screendump("ar-04-preview.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 100,
              "archive renders preview (%d px)" % n)
        b.key("esc", 0.8)

        # Extract all: the original file still exists, so
        # it must come back renamed, never overwritten.
        b.key("x", 1.0)
        b.wait_for("archive: extracted aaa-ardata-1.txt", 30)
        check(True, "extract renamed on collision")
        b.key("esc", 0.8)
        b.key("esc", 1.0)
        out = b.cmd_output("cat aaa-ardata-1.txt")
        check("ARCHIVE-CONTENT-456" in out,
              "extracted content matches: %r" % out[:120])
        out = b.cmd_output("cat aaa-ardata.txt")
        check("ARCHIVE-CONTENT-456" in out,
              "original file untouched: %r" % out[:120])
        out = b.cmd_output("ls")
        check("archive-" in out and ".zip" in out,
              "archive visible in ls")
        out = b.cmd_output("echo AR_ALIVE")
        check("AR_ALIVE" in out,
              "shell alive after archive: %r" % out[:120])
        time.sleep(1.0)
        print("ARCHIVE TEST PASSED")
        return 0
    except (ArchiveFailure, ai.Failure) as exc:
        print("ARCHIVE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
