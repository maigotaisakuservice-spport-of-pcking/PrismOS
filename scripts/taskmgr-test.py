#!/usr/bin/env python3
"""Task Manager test (110-app program batch 2): the
isolated Task Manager guest renders the shell-side
session ledger and measured memory, ending a background
session from the guest really destroys it (reopening
the app starts a fresh session), ending the Clock works
the same way, the Task Manager refuses to end itself,
and the shell stays alive throughout.
"""
import importlib.util
import os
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


class TaskmgrFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise TaskmgrFailure(what)
    print("ok:", what)


def main():
    os.chdir(os.path.join(HERE, ".."))
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        # Window geometry (same computation as the
        # appisolation test).
        w, h, raw = b.screendump("tm-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        # Two background sessions: Notes (F5) and Clock
        # (Ctrl+L). The sessions must stay alive
        # (suspended), so leave Notes with F1: the Notes
        # guest itself exits on Esc by design (mirroring
        # the old in-shell behavior), which would end
        # its session normally.
        b.key("f5", 1.0)
        b.wait_for("guisess: session started for "
                   "app-notes.elf", 20)
        b.wait_for("notes: isolated app started", 20)
        check(True, "notes session started")
        b.key("f1", 1.0)
        b.key("ctrl-l", 1.0)
        b.wait_for("guisess: session started for "
                   "app-clock.elf", 20)
        b.wait_for("clock: isolated app started", 20)
        check(True, "clock session started")
        b.key("esc", 1.0)

        # Open the Task Manager (Ctrl+S). The guest must
        # render the summary and the session list.
        b.key("ctrl-s", 1.0)
        b.wait_for("guisess: session started for "
                   "app-taskmgr.elf", 20)
        b.wait_for("taskmgr: isolated app started", 20)
        check(True, "taskmgr session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("tm-01-list.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 400)
        check(n > 200,
              "task manager renders summary and list "
              "(%d px)" % n)

        # Sessions sort by app id: Terminal, Notes,
        # Clock, Task Manager. Selection starts on the
        # Terminal; one Down lands on Notes. K ends it.
        b.key("down", 0.5)
        b.key("k", 0.5)
        b.wait_for("taskmgr: ended session 'Notes'", 20)
        check(True, "notes session ended from the guest")

        # After the kill the selection clamps onto the
        # Clock (Terminal, Clock, Task Manager). K ends
        # it too.
        b.key("k", 0.5)
        b.wait_for("taskmgr: ended session 'Clock'", 20)
        check(True, "clock session ended from the guest")

        # Only the Terminal and the Task Manager remain;
        # the selection now sits on the Task Manager
        # itself (index 1). K must not end it: no "ended"
        # line appears and the guest keeps rendering.
        b.key("k", 0.5)
        time.sleep(1.0)
        w, h, raw = b.screendump("tm-02-self.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 400)
        check(n > 200,
              "task manager still renders (%d px)" % n)
        tail = bytes(b.buf[-2000:])
        check(b"taskmgr: ended session 'Task Manager'"
              not in tail,
              "task manager did not end itself")

        # Esc leaves to the terminal; the shell answers.
        b.key("esc", 1.0)
        out = b.cmd_output("echo TM_ALIVE")
        check("TM_ALIVE" in out,
              "shell alive after the kills: %r" % out[:120])

        # Reopening Notes starts a FRESH session (the old
        # one was really destroyed, not just hidden).
        b.key("f5", 1.0)
        b.wait_for("guisess: session started for "
                   "app-notes.elf", 20)
        b.wait_for("notes: isolated app started", 20)
        check(True, "notes restarted fresh on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)
        print("TASKMGR TEST PASSED")
        return 0
    except (TaskmgrFailure, ai.Failure) as exc:
        print("TASKMGR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
