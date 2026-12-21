#!/usr/bin/env python3
"""Prism Security test (110-app program batch 7): the
isolated Prism Security guest renders the shell-side
rule-based scan (file integrity against a baseline,
audit-log behavior, policy posture), a normal system
produces no warnings, and a real change to a protected
file (settings.txt rewritten by the Policy Editor) is
detected after the baseline is recorded, then clears
when the baseline is updated again.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x5 to the 31st tile,
Enter.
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


class SecurityFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise SecurityFailure(what)
    print("ok:", what)


def last_opened(b):
    """(findings, warnings) from the newest opened line."""
    ms = re.findall(
        rb"prismsec: opened, findings (\d+), warnings (\d+)",
        bytes(b.buf))
    if not ms:
        return None
    return int(ms[-1][0]), int(ms[-1][1])


def last_scan_warnings(b):
    ms = re.findall(
        rb"prismsec: scan, findings \d+, warnings (\d+)",
        bytes(b.buf))
    if not ms:
        return None
    return int(ms[-1])


def open_prismsec(b):
    """Open Prism Security from the launcher (tile 31)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20)
    for _ in range(5):
        b.key("down", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Prism Security", 20)
    # The enter hook scans and logs on every open.
    b.wait_for("prismsec: opened, findings ", 20)


def policy_toggle_guest_login(b, first=False):
    """Toggle guest_login in the Policy Editor and save;
    this rewrites settings.txt for real. The guest logs
    its start only once; later opens resume it."""
    b.key("ctrl-y", 1.0)
    if first:
        b.wait_for("policy: isolated app started", 20)
    else:
        time.sleep(1.0)
    for _ in range(4):
        b.key("down", 0.3)
    b.key("right", 0.5)
    b.key("s", 0.5)
    b.wait_for("policy: saved", 20)
    b.key("esc", 1.0)
    time.sleep(0.5)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        # Window geometry (same computation as the
        # appisolation test).
        w, h, raw = b.screendump("ps-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        # Create settings.txt first (a protected file)
        # through a real policy save.
        policy_toggle_guest_login(b, first=True)
        check(True, "policy saved, settings.txt written")

        # Open Prism Security. A normal system must
        # produce no warnings (posture notes are info).
        open_prismsec(b)
        check(b"guisess: session started for "
              b"app-prismsec.elf" in bytes(b.buf) and
              b"prismsec: isolated app started" in
              bytes(b.buf),
              "prismsec session started")
        opened = last_opened(b)
        check(opened is not None and opened[1] == 0,
              "normal state has no warnings: %r" % (opened,))
        time.sleep(1.0)
        w, h, raw = b.screendump("ps-01-findings.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "prism security renders findings (%d px)" % n)

        # Record the integrity baseline, then rescan:
        # still no warnings.
        b.key("b", 0.5)
        b.wait_for("prismsec: baseline updated, ", 20)
        m = re.findall(rb"prismsec: baseline updated, "
                       rb"(\d+) files", bytes(b.buf))
        check(m and int(m[-1]) >= 1,
              "baseline recorded protected files: %r"
              % (m[-1] if m else None,))
        b.key("s", 0.5)
        b.wait_for("prismsec: scan, findings ", 20)
        check(last_scan_warnings(b) == 0,
              "rescan after baseline has no warnings")

        # Change a protected file for real (policy save
        # rewrites settings.txt), then reopen: the scan
        # on open must flag settings.txt.
        b.key("esc", 1.0)
        time.sleep(0.5)
        policy_toggle_guest_login(b)
        open_prismsec(b)
        opened = last_opened(b)
        check(opened is not None and opened[1] >= 1,
              "changed protected file detected: %r"
              % (opened,))
        check(b"prismsec: warning: settings.txt" in
              bytes(b.buf),
              "warning names settings.txt")

        # Updating the baseline after review clears it.
        b.key("b", 0.5)
        b.wait_for("prismsec: baseline updated, ", 20)
        b.key("s", 0.5)
        b.wait_for("prismsec: scan, findings ", 20)
        check(last_scan_warnings(b) == 0,
              "warnings clear after baseline update")

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo PS_ALIVE")
        check("PS_ALIVE" in out,
              "shell alive after prism security: %r"
              % out[:120])
        print("SECURITY APP TEST PASSED")
        return 0
    except (SecurityFailure, ai.Failure) as exc:
        print("SECURITY APP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
