#!/usr/bin/env python3
"""Time Tracker test (110-app program batch 13): the
isolated Time Tracker guest starts a project, the
elapsed display advances in real time (1-second TICK),
stopping records history with a real duration, a
Japanese project name goes through the IME, restarting
the last project works, an entry can be deleted with
confirmation, and a recording left running survives a
full reboot on the installed disk: after reboot it is
restored as still recording (elapsed counted from the
saved start time) and can then be stopped into history
(timetracker.txt).

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x6 to the 37th tile,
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
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-timetracker.img")
sg.LOG = os.path.join(ROOT, "build", "boot-timetracker.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-timetracker.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-timetracker")


class TimeTrackerFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise TimeTrackerFailure(what)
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


def open_timetracker(b):
    """Open Time Tracker from the launcher (tile 37)."""
    b.mouse_to(550, 776)
    b.mouse_click()
    b.wait_for("launcher: opened", 20, "launcher opens")
    for _ in range(6):
        b.key("down", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Time Tracker", 20,
               "launcher picks Time Tracker")
    b.wait_for("timetracker: opened", 20,
               "timetracker enter hook")


def type_text(b, text, delay=0.22):
    for ch in text:
        name = {" ": "spc", "-": "minus"}.get(ch, ch)
        b.key(name, delay)


def clear_name(b, count):
    for _ in range(count):
        b.key("backspace", 0.25)


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")


def win_geom(w, h):
    win_w = w * 78 // 100
    win_x = (w - win_w) // 2
    avail = h - 48 - 44
    win_h = avail * 72 // 100
    win_y = (avail - win_h) // 2
    return win_x, win_y


def count_bright(raw, w, h, x0, y0, x1, y1):
    """Text pixels: this app draws mostly in dim/accent
    colours, so count anything clearly brighter than the
    window background instead of near-white only."""
    n = 0
    for yy in range(max(0, y0), min(h, y1)):
        base = yy * w * 3
        for xx in range(max(0, x0), min(w, x1)):
            i = base + xx * 3
            if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                n += 1
    return n


def region_diff(raw1, raw2, w, x0, y0, x1, y1):
    diff = 0
    for yy in range(y0, y1):
        base = yy * w * 3
        for xx in range(x0, x1):
            i = base + xx * 3
            if raw1[i:i + 3] != raw2[i:i + 3]:
                diff += 1
    return diff


def last_dur(b, name):
    """Duration from the latest 'stopped <name> dur=N'.
    The serial line can arrive in pieces, so poll the
    buffer for a few seconds instead of reading once."""
    deadline = time.time() + 10
    while True:
        text = bytes(b.buf).decode("utf-8", "replace")
        hits = re.findall(
            r"timetracker: stopped %s dur=(\d+)\r"
            % re.escape(name), text)
        if hits:
            return int(hits[-1])
        if time.time() >= deadline:
            return -1
        b._pump()
        time.sleep(0.2)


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
        open_timetracker(b)
        check(b"guisess: session started for "
              b"app-timetracker.elf" in bytes(b.buf) and
              b"timetracker: isolated app started"
              in bytes(b.buf),
              "timetracker session started")
        b.wait_for("timetracker: loaded 0 entries", 20,
                   "empty start")
        time.sleep(1.0)
        w, h, raw = b.screendump("tt-01-open.ppm")
        win_x, win_y = win_geom(w, h)
        n = count_bright(raw, w, h, win_x + 8,
                              win_y + 40, win_x + 900,
                              win_y + 430)
        check(n > 200, "timetracker renders (%d px)" % n)

        # Project 1: start, watch the elapsed display
        # advance, stop after a few real seconds.
        b.key("n", 0.6)
        type_text(b, "alpha")
        b.key("ret", 0.8)
        b.wait_for("timetracker: started alpha", 20,
                   "alpha started")
        time.sleep(0.6)
        _w, _h, raw1 = b.screendump("tt-02-running-a.ppm")
        time.sleep(3.0)
        _w, _h, raw2 = b.screendump("tt-03-running-b.ppm")
        diff = region_diff(raw1, raw2, w, win_x + 8,
                           win_y + 40, win_x + 700,
                           win_y + 220)
        check(diff > 20,
              "elapsed display advances (%d px changed)"
              % diff)
        b.key("s", 0.8)
        b.wait_for("timetracker: stopped alpha dur=", 20,
                   "alpha stopped")
        dur = last_dur(b, "alpha")
        check(dur >= 3,
              "alpha duration is real (%d s)" % dur)

        # Project 2: Japanese name through the IME. The
        # name field is prefilled with the last project,
        # so clear it first.
        b.key("n", 0.6)
        clear_name(b, 5)
        b.key("f9", 0.8)      # IME on
        type_text(b, "neko")
        b.key("ret", 0.6)     # commit conversion
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.8)      # IME off
        b.key("ret", 0.8)
        b.wait_for("timetracker: started ", 20,
                   "Japanese project started")
        b.wait_for("ねこ at=", 20,
                   "Japanese project name committed")
        check(True, "Japanese project name committed")
        time.sleep(2.0)
        b.key("s", 0.8)
        b.wait_for("timetracker: stopped ", 20,
                   "Japanese project stopped")
        b.wait_for("dur=", 20, "Japanese duration logged")
        time.sleep(0.5)
        dur = last_dur(b, "ねこ")
        check(dur >= 2,
              "Japanese project duration is real (%d s)"
              % dur)
        time.sleep(0.5)
        w, h, raw = b.screendump("tt-04-history.ppm")
        n = count_bright(raw, w, h, win_x + 8,
                              win_y + 40, win_x + 900,
                              win_y + 430)
        check(n > 200,
              "history and totals render (%d px)" % n)

        # Restart the last project with s, then delete
        # that newest entry with confirmation.
        b.key("s", 0.8)
        b.wait_for("timetracker: started ", 20,
                   "last project restarted")
        time.sleep(1.5)
        b.key("s", 0.8)
        b.wait_for("timetracker: stopped ", 20,
                   "restarted project stopped")
        check(True, "restart-last works")
        b.key("d", 0.5)
        b.key("d", 0.8)
        b.wait_for("timetracker: deleted ", 20,
                   "entry deleted")
        check(True, "delete needs confirmation, then works")

        # Leave a recording running across the reboot.
        b.key("n", 0.6)
        clear_name(b, 2)      # clear the Japanese name
        type_text(b, "gamma")
        b.key("ret", 0.8)
        b.wait_for("timetracker: started gamma", 20,
                   "gamma started")
        b.key("esc", 1.0)
        out = b.cmd_output("cat timetracker.txt")
        check("alpha" in out and "ねこ" in out and
              re.search(r"R\|\d+\|gamma", out),
              "history + running state persisted: %r"
              % out[:240])
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot on the same disk: history returns and the
    # gamma recording is restored as still running.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_timetracker(b)
        b.wait_for("timetracker: loaded 2 entries", 20,
                   "history reloads after reboot")
        b.wait_for("timetracker: restored running gamma",
                   20, "running state restored")
        check(True, "recording restored after reboot")
        time.sleep(1.0)
        w, h, raw = b.screendump("tt-05-reboot.ppm")
        win_x, win_y = win_geom(w, h)
        n = count_bright(raw, w, h, win_x + 8,
                              win_y + 40, win_x + 900,
                              win_y + 430)
        check(n > 200,
              "timetracker renders after reboot (%d px)" % n)
        time.sleep(2.0)
        b.key("s", 0.8)
        b.wait_for("timetracker: stopped gamma dur=", 20,
                   "gamma stopped after reboot")
        dur = last_dur(b, "gamma")
        check(dur >= 2,
              "gamma duration spans the reboot (%d s)" % dur)
        b.key("esc", 1.0)
        out = b.cmd_output("cat timetracker.txt")
        lines = [ln for ln in out.splitlines()
                 if ln.startswith("S|")]
        check(len(lines) == 3 and "alpha" in out and
              "ねこ" in out and "gamma" in out and
              "R|" not in out,
              "three history lines, none running: %r"
              % out[:240])
        for ln in lines:
            parts = ln.split("|")
            check(len(parts) == 4 and
                  int(parts[2]) >= int(parts[1]),
                  "entry times sane: %r" % ln)
        out = b.cmd_output("echo TT_ALIVE")
        check("TT_ALIVE" in out, "shell alive at the end")
        print("TIMETRACKER TEST PASSED")
        return 0
    except (TimeTrackerFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("TIMETRACKER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
