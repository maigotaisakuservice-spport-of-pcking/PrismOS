#!/usr/bin/env python3
"""Pomodoro Timer test (batch 56, 107/110). Default 25/5/15/4 config, work set to 1 minute, real-time countdown ticks, skip completes and records a session, state saved to pomodoro.txt."""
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
                       "test-disk-pomodoro.img")
sg.LOG = os.path.join(ROOT, "build", "boot-pomodoro.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-pomodoro.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-pomodoro")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click(btn=1):
        b.hmp("mouse_button %d" % btn); time.sleep(1.2)
        b.hmp("mouse_button 0"); time.sleep(0.5)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)
    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)

def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")

def open_launcher(b):
    for _ in range(3):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")

def open_app(b):
    open_launcher(b)
    for _ in range(21):
        b.key("down", 0.4)
    for _ in range(4):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Pomodoro Timer", 20,
               "launcher picks Pomodoro Timer")
    b.wait_for("pomodoro: opened", 20, "enter hook")
    b.wait_for("pomodoro: isolated app started", 30,
               "guest running")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def bright_px(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    bright = 0
    for yy in range(80, min(h, 650)):
        base = yy * w * 3
        for xx in range(80, min(w, 1150)):
            j = base + xx * 3
            if raw[j] + raw[j+1] + raw[j+2] > 330:
                bright += 1
    return bright

def bootlog():
    return open(os.path.join(
        ROOT, "build", "boot-pomodoro.log"),
        "rb").read().decode("utf-8", "replace")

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
        open_app(b)
        b.wait_for("pomodoro: ready phase 0 remain 1500",
                   30, "pomodoro ready 25:00")
        b.wait_for("cfg 25/5/15/4", 20, "default config")
        bright = bright_px(b, "pomodoro-01.ppm")
        check(bright > 1000,
              "pomodoro renders (%d px)" % bright)
        # Work 25 -> 1 minute.
        for _ in range(24):
            b.key("left", 0.15)
        b.wait_for("cfg 1/5/15/4", 20, "work set to 1 min")
        check(True, "config change works")
        # Start, let real seconds tick, pause.
        b.key("spc", 0.8)
        b.wait_for("pomodoro: started phase 0 remain 60",
                   20, "timer started")
        time.sleep(3.5)
        b.key("spc", 0.8)
        b.wait_for("pomodoro: paused", 20, "timer paused")
        m = re.findall(r"pomodoro: paused phase 0 remain (\d+)",
                       bootlog())
        check(bool(m) and 50 <= int(m[-1]) <= 58,
              "countdown ticked in real time: %r" % (m[-1:],))
        # Skip completes the work session and records it.
        b.key("s", 0.8)
        b.wait_for("pomodoro: work-done phase 1",
                   20, "work done -> break")
        b.wait_for("done 1 today 1", 20, "session recorded")
        check(True, "session completion recorded")
        esc_to_terminal(b)
        out = b.cmd_output("cat pomodoro.txt")
        check("1 5 15 4 1 1" in out,
              "config and record saved: %r" % out[:120])
        out = b.cmd_output("echo POMODORO_DONE")
        check("POMODORO_DONE" in out, "shell alive")
        print("POMODORO TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("POMODORO TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("POMODORO TEST FAILED:", e)
        sys.exit(1)
