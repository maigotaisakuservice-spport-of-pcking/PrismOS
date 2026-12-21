#!/usr/bin/env python3
"""typing test (batch 51)."""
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
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-typing.img")
sg.LOG = os.path.join(ROOT, "build", "boot-typing.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-typing.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-typing")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click():
        b.hmp("mouse_button 1"); time.sleep(1.2)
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
    for _ in range(18):
        b.key("down", 0.5)
    for _ in range(3):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Typing Practice", 20,
               "launcher picks Typing Practice")
    b.wait_for("typing: opened", 20, "enter hook")
    b.wait_for("typing: isolated app started", 30,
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
        b.wait_for("typing: ready level 1 text 1", 30, "ready")
        print("ok: level 1 ready")
        # One mistake first, then the whole sentence.
        b.key("x", 0.5)
        for ch in "the quick brown fox jumps over the lazy dog":
            b.key("spc" if ch == " " else ch, 0.25)
        b.wait_for("typing: result level 1 correct 43 "
                   "incorrect 1 accuracy 97 wpm", 30,
                   "result with one mistake")
        b.wait_for("history 1", 30, "history saved")
        print("ok: full sentence judged, accuracy 97 percent")
        b.key("ret", 0.8)
        b.wait_for("typing: ready level 1 text 2", 30, "next text")
        b.key("tab", 0.8)
        b.wait_for("typing: ready level 2 text 1", 30, "level 2")
        print("ok: next text and level switch")
        # Reopen: the session resumes (level 2), cycle Tab
        # back to level 1, then a perfect run must show
        # history 2 (persisted across reopen).
        esc_to_terminal(b)
        open_launcher(b)
        for _ in range(18):
            b.key("down", 0.5)
        for _ in range(3):
            b.key("right", 0.5)
        b.key("ret", 1.0)
        b.wait_for("launcher: Typing Practice", 20, "reopen pick")
        b.wait_for("typing: opened", 20, "reopen hook")
        b.key("tab", 0.8)
        b.wait_for("typing: ready level 3 text 1", 30, "level 3")
        b.key("tab", 0.8)
        b.wait_for("typing: ready level 1 text 1", 30, "level 1 again")
        for ch in "the quick brown fox jumps over the lazy dog":
            b.key("spc" if ch == " " else ch, 0.25)
        b.wait_for("typing: result level 1 correct 43 "
                   "incorrect 0 accuracy 100 wpm", 30,
                   "perfect run")
        b.wait_for("history 2", 30, "history persisted")
        print("ok: history persisted across reopen")
        time.sleep(1.0)
        w, h, raw = b.screendump("typing-01.ppm")
        esc_to_terminal(b)
        out = b.cmd_output("echo TYPING_DONE")
        check("TYPING_DONE" in out, "shell alive")
        print("TYPING TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("TYPING TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("TYPING TEST FAILED:", e)
        sys.exit(1)
