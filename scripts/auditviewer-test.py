#!/usr/bin/env python3
"""Audit Log Viewer test (110-app program batch 3): the
isolated Audit Log Viewer guest renders the shell-side
audit log (real entries, real hash-chain verification),
scrolling and re-verifying from the guest work, and the
shell stays alive throughout.
"""
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ai = _load("appisolation_test", "appisolation-test.py")


class AuditviewerFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise AuditviewerFailure(what)
    print("ok:", what)


def main():
    os.chdir(os.path.join(HERE, ".."))
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        # Window geometry (same computation as the
        # appisolation test).
        w, h, raw = b.screendump("av-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        # Generate real audit entries first: running a
        # compat guest logs a "compat-run" event. Two
        # runs give the viewer more than one entry.
        out = b.cmd_output("run hello.elf")
        check("exited with code 0" in out,
              "hello.elf ran: %r" % out[:120])
        out = b.cmd_output("run calc.elf")
        check("exited with code 0" in out,
              "calc.elf ran: %r" % out[:120])
        # The shell audit command proves the log has real
        # entries before the viewer opens.
        out = b.cmd_output("audit")
        check("compat-run" in out and "seq=" in out,
              "audit log has entries: %r" % out[:120])

        # Open the Audit Log Viewer (Ctrl+X). The guest
        # must render the summary, the entry list and the
        # selected entry detail.
        b.key("ctrl-x", 1.0)
        b.wait_for("guisess: session started for "
                   "app-auditview.elf", 20)
        b.wait_for("auditviewer: isolated app started", 20)
        check(True, "auditviewer session started")
        # The "opened" line is logged by the enter hook
        # before the guest starts, so it is already in
        # the buffer here.
        m = re.search(rb"auditviewer: opened, (\d+) entries, "
                      rb"chain ok", bytes(b.buf))
        check(m is not None and int(m.group(1)) >= 1,
              "viewer opened with entries, chain ok: %r"
              % (m.group(0) if m else None))
        time.sleep(1.0)
        w, h, raw = b.screendump("av-01-list.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 400)
        check(n > 200,
              "audit log viewer renders list and detail "
              "(%d px)" % n)

        # Scroll up through the entries and back down;
        # the guest keeps rendering.
        b.key("up", 0.5)
        b.key("up", 0.5)
        b.key("pgup", 0.5)
        b.key("pgdn", 0.5)
        b.key("down", 0.5)
        time.sleep(1.0)
        w, h, raw = b.screendump("av-02-scrolled.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 400)
        check(n > 200,
              "viewer still renders after scrolling "
              "(%d px)" % n)

        # V re-runs the chain verification on the shell
        # side and logs the real result.
        b.key("v", 0.5)
        b.wait_for("auditviewer: verify, ", 20)
        m = re.search(rb"auditviewer: verify, (\d+) entries, "
                      rb"chain ok", bytes(b.buf))
        check(m is not None and int(m.group(1)) >= 1,
              "re-verify from the guest: chain ok")

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo AV_ALIVE")
        check("AV_ALIVE" in out,
              "shell alive after the viewer: %r" % out[:120])

        # Reopening re-enters the viewer (enter hook logs
        # the count and chain state again).
        b.key("ctrl-x", 1.0)
        b.wait_for("auditviewer: opened, ", 20)
        check(True, "viewer reopened")
        b.key("esc", 1.0)
        time.sleep(1.0)
        print("AUDITVIEWER TEST PASSED")
        return 0
    except (AuditviewerFailure, ai.Failure) as exc:
        print("AUDITVIEWER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
