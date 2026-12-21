#!/usr/bin/env python3
"""Performance Monitor test (110-app program batch 6):
the isolated Performance Monitor guest renders the
shell-side measured values (physical memory, kernel
heap, uptime, session ledger) and its own history
graph, updates once a second, and the shell stays
alive throughout.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x4 + Right x5 to the
30th tile, Enter.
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


class PerfmonFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise PerfmonFailure(what)
    print("ok:", what)


def open_perfmon(b):
    """Open Performance Monitor from the launcher
    (tile 30)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(4):
        b.key("down", 0.4)
    for _ in range(5):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Performance Monitor", 20)
    # The enter hook logs on every open; the session
    # itself only starts once (later opens resume it).
    b.wait_for("perfmon: opened, ", 20)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        # Window geometry (same computation as the
        # appisolation test).
        w, h, raw = b.screendump("pm-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        open_perfmon(b)
        check(b"guisess: session started for "
              b"app-perfmon.elf" in bytes(b.buf) and
              b"perfmon: isolated app started" in
              bytes(b.buf),
              "perfmon session started")
        # The "opened" line is logged by the enter hook
        # before the guest starts, so it is already in
        # the buffer here. Memory total is a real
        # measured value and the used percentage is
        # within range.
        m = re.search(rb"perfmon: opened, mem (\d+) MB, "
                      rb"used (\d+)%",
                      bytes(b.buf))
        check(m is not None and int(m.group(1)) >= 64 and
              0 <= int(m.group(2)) <= 100,
              "viewer opened with measured memory: %r"
              % (m.group(0) if m else None))
        # Let a few one-second ticks accumulate history.
        time.sleep(3.5)
        w, h, raw = b.screendump("pm-01-graph.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "performance monitor renders values and "
              "graphs (%d px)" % n)

        # Refresh keeps rendering.
        b.key("r", 0.5)
        time.sleep(1.5)
        w, h, raw = b.screendump("pm-02-refresh.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "viewer still renders after refresh "
              "(%d px)" % n)

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo PM_ALIVE")
        check("PM_ALIVE" in out,
              "shell alive after performance monitor: %r"
              % out[:120])

        # Reopening re-enters (enter hook logs again).
        open_perfmon(b)
        check(True, "performance monitor reopened")
        b.key("esc", 1.0)
        time.sleep(1.0)
        print("PERFMON TEST PASSED")
        return 0
    except (PerfmonFailure, ai.Failure) as exc:
        print("PERFMON TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
