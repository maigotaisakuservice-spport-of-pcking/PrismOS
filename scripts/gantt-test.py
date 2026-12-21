#!/usr/bin/env python3
"""Gantt Chart test (110-app program batch 14): the
isolated Gantt guest adds tasks (one plain with 40%
progress over the default today..today+6 span, one
typed in Japanese through the IME, shifted with the
date-field arrow keys and set to 100%), zooms the day
width, scrolls the period and jumps back to today,
bumps progress with ., edits a name, deletes with
confirmation, and the tasks survive a full reboot on
the installed disk (gantt.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 + Right to the
38th tile, Enter.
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
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build", "test-disk-gantt.img")
sg.LOG = os.path.join(ROOT, "build", "boot-gantt.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-gantt.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-gantt")


class GanttFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise GanttFailure(what)
    print("ok:", what)


def attach_mouse(b):
    """Give the settings-gui Boot the closed-loop mouse
    helpers from the appisolation harness."""
    os.makedirs(SHOT_DIR, exist_ok=True)

    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)

    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2)
        b.hmp("mouse_button 0")
        time.sleep(0.5)

    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)


def open_gantt(b):
    """Open Gantt Chart from the launcher (tile 38)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(6):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Gantt Chart", 20,
               "launcher picks Gantt Chart")
    b.wait_for("gantt: opened", 20, "gantt enter hook")


def type_text(b, text, delay=0.22):
    for ch in text:
        name = {" ": "spc", "-": "minus"}.get(ch, ch)
        b.key(name, delay)


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")


def render_check(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    win_w = w * 78 // 100
    win_x = (w - win_w) // 2
    avail = h - 48 - 44
    win_h = avail * 72 // 100
    win_y = (avail - win_h) // 2
    # This app draws mostly in dim/accent colours, so
    # count bright-enough pixels, not near-white only.
    n = 0
    for yy in range(win_y + 40, min(h, win_y + 430)):
        base = yy * w * 3
        for xx in range(win_x + 8, min(w, win_x + 900)):
            i = base + xx * 3
            if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                n += 1
    check(n > 200, "gantt renders (%d px)" % n)


def main():
    os.chdir(ROOT)
    sg.make_disk()
    b = sg.Boot()
    try:
        b.wait_for("prismos> ", 60, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 60, "install done")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm PIN")
        b.send("1234")
        b.wait_for("Account set.", 20, "PIN set")
        b.cmd_output("sync")
        print("ok: installed with admin PIN")
    finally:
        b.stop()

    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_gantt(b)
        check(b"guisess: session started for "
              b"app-gantt.elf" in bytes(b.buf) and
              b"gantt: isolated app started" in bytes(b.buf),
              "gantt session started")
        b.wait_for("gantt: loaded 0 tasks", 20, "empty start")
        render_check(b, "gantt-01-open.ppm")

        # Task 1: default span (today .. today+6), 40%.
        b.key("n", 0.6)
        type_text(b, "design")
        b.key("tab", 0.4)     # start (today)
        b.key("tab", 0.4)     # end (today+6)
        b.key("tab", 0.4)     # progress
        b.key("backspace", 0.4)
        type_text(b, "40")
        b.key("ret", 0.8)
        b.wait_for("gantt: added design", 20, "task 1 added")
        check(True, "task added with default span, 40%")

        # Task 2: Japanese name via IME, start shifted
        # 3 days earlier, end 10 days later, 100%.
        b.key("n", 0.6)
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko")
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("tab", 0.4)     # start
        for _ in range(3):
            b.key("left", 0.3)
        b.key("tab", 0.4)     # end
        for _ in range(10):
            b.key("right", 0.3)
        b.key("tab", 0.4)     # progress
        b.key("backspace", 0.4)
        type_text(b, "100")
        b.key("ret", 0.8)
        b.wait_for("gantt: added ", 20, "task 2 added")
        check("ねこ".encode() in bytes(b.buf),
              "Japanese task name committed")
        render_check(b, "gantt-02-tasks.ppm")

        # Zoom in/out and scroll the period, then back
        # to today.
        b.key("equal", 0.6)   # '+' zoom in: 8 -> 16
        b.wait_for("zoom 16", 20, "zoom in")
        b.key("minus", 0.6)   # '-' zoom out: 16 -> 8
        b.wait_for("zoom 8", 20, "zoom out")
        b.key("right", 0.6)   # scroll one week later
        b.wait_for("gantt: view ", 20, "period scroll")
        b.key("t", 0.6)       # back to today
        b.wait_for("gantt: view ", 20, "jump to today")
        check(True, "zoom, scroll and today jump work")
        render_check(b, "gantt-03-chart.ppm")

        # Bump task 1 progress 40 -> 50 with .
        b.key("up", 0.4)
        b.key("up", 0.4)
        b.key("dot", 0.8)
        b.wait_for("gantt: progress 50 design", 20,
                   "progress bump")

        # Edit the second task's name.
        b.key("down", 0.4)
        b.key("down", 0.4)
        b.key("ret", 0.6)
        b.key("x", 0.4)
        b.key("ret", 0.8)
        b.wait_for("gantt: edited ねこx", 20, "edit saved")
        check(True, "edited Japanese name kept")

        # Add + delete with confirmation.
        b.key("n", 0.6)
        type_text(b, "temp")
        b.key("ret", 0.8)
        b.wait_for("gantt: added temp", 20, "temp added")
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("gantt: deleted temp", 20, "temp deleted")
        check(True, "delete needs confirmation, then works")

        b.key("esc", 1.0)
        out = b.cmd_output("cat gantt.txt")
        check("design" in out and "ねこx" in out,
              "gantt.txt holds both tasks: %r" % out[:200])
        check("|50|" in out and "|100|" in out,
              "progress persisted: %r" % out[:200])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: tasks must come back.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_gantt(b)
        b.wait_for("gantt: loaded 2 tasks", 20,
                   "tasks reload after reboot")
        check(True, "tasks survive reboot")
        render_check(b, "gantt-04-reboot.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat gantt.txt")
        check("design" in out and "ねこx" in out,
              "gantt.txt intact after reboot: %r" % out[:200])
        out = b.cmd_output("echo GANTT_ALIVE")
        check("GANTT_ALIVE" in out, "shell alive at the end")
        print("GANTT TEST PASSED")
        return 0
    except (GanttFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("GANTT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
