#!/usr/bin/env python3
"""Device Manager test (110-app program batch 5): the
isolated Device Manager guest renders the shell-side
device enumeration (CPU, memory, display, storage,
network, audio, input, USB, PCI functions) with real
states, selection and paging work, and the shell stays
alive throughout.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x4 + Right x4 to the
29th tile, Enter.
"""
import importlib.util
import os
import re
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


class DevmgrFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise DevmgrFailure(what)
    print("ok:", what)


def open_devmgr(b):
    """Open Device Manager from the launcher (tile 29)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(4):
        b.key("down", 0.4)
    for _ in range(4):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Device Manager", 20)
    # The enter hook logs on every open; the session
    # itself only starts once (later opens resume it).
    b.wait_for("devmgr: opened, ", 20)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        # Window geometry (same computation as the
        # appisolation test).
        w, h, raw = b.screendump("dv-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        open_devmgr(b)
        check(b"guisess: session started for "
              b"app-devmgr.elf" in bytes(b.buf) and
              b"devmgr: isolated app started" in
              bytes(b.buf),
              "devmgr session started")
        # The "opened" line is logged by the enter hook
        # before the guest starts, so it is already in
        # the buffer here. A real enumeration has well
        # over a dozen entries and several working ones.
        m = re.search(rb"devmgr: opened, (\d+) devices, "
                      rb"(\d+) working, (\d+) no driver",
                      bytes(b.buf))
        check(m is not None and int(m.group(1)) >= 15 and
              int(m.group(2)) >= 5,
              "viewer opened with a real enumeration: %r"
              % (m.group(0) if m else None))
        time.sleep(1.0)
        w, h, raw = b.screendump("dv-01-list.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "device manager renders devices and detail "
              "(%d px)" % n)

        # Selection, paging and refresh keep rendering.
        b.key("down", 0.5)
        b.key("down", 0.5)
        b.key("pgdn", 0.5)
        b.key("pgup", 0.5)
        b.key("r", 0.5)
        time.sleep(1.0)
        w, h, raw = b.screendump("dv-02-refresh.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "viewer still renders after keys (%d px)" % n)

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo DV_ALIVE")
        check("DV_ALIVE" in out,
              "shell alive after device manager: %r"
              % out[:120])

        # Reopening re-enters (enter hook logs again).
        open_devmgr(b)
        check(True, "device manager reopened")
        b.key("esc", 1.0)
        time.sleep(1.0)
        print("DEVMGR TEST PASSED")
        return 0
    except (DevmgrFailure, ai.Failure) as exc:
        print("DEVMGR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
