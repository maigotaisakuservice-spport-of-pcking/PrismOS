#!/usr/bin/env python3
"""Board Games test (batch 56, 110/110). Chess e2e4 plus AI reply, illegal move refused, shogi 7g7f plus AI reply, go d4 plus AI reply."""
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
                       "test-disk-boardgames.img")
sg.LOG = os.path.join(ROOT, "build", "boot-boardgames.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-boardgames.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-boardgames")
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
    for _ in range(22):
        b.key("down", 0.4)
    for _ in range(1):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Board Games", 20,
               "launcher picks Board Games")
    b.wait_for("boardgames: opened", 20, "enter hook")
    b.wait_for("boardgames: isolated app started", 30,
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
        ROOT, "build", "boot-boardgames.log"),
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
        b.wait_for("boardgames: ready game 0 ai 1 turn 1",
                   30, "chess ready")
        bright = bright_px(b, "boardgames-01.ppm")
        check(bright > 1000,
              "chess board renders (%d px)" % bright)
        # Chess: e2e4, AI replies.
        for ch in "e2e4":
            b.key(ch, 0.3)
        b.key("ret", 1.0)
        b.wait_for("boardgames: moved game 0", 20, "e2e4")
        b.wait_for("boardgames: ai-moved game 0", 60,
                   "chess AI reply")
        b.wait_for("moves 2", 20, "two moves played")
        check(True, "chess move and AI reply")
        # Illegal move is refused.
        for ch in "e2e5":
            b.key(ch, 0.3)
        b.key("ret", 0.8)
        b.wait_for("boardgames: illegal move", 20,
                   "illegal refused")
        check(True, "illegal chess move refused")
        # Shogi via Tab: 7g7f, AI replies.
        b.key("tab", 0.8)
        b.wait_for("boardgames: new game 1", 20, "shogi")
        for ch in "7g7f":
            b.key(ch, 0.3)
        b.key("ret", 1.0)
        b.wait_for("boardgames: moved game 1", 20, "7g7f")
        b.wait_for("boardgames: ai-moved game 1", 90,
                   "shogi AI reply")
        check(True, "shogi move and AI reply")
        # Go via Tab: d4 (black), AI (white) replies.
        b.key("tab", 0.8)
        b.wait_for("boardgames: new game 2", 20, "go")
        for ch in "d4":
            b.key(ch, 0.3)
        b.key("ret", 1.0)
        b.wait_for("boardgames: moved game 2", 20, "d4")
        b.wait_for("boardgames: ai-moved game 2", 60,
                   "go AI reply")
        b.wait_for("moves 2", 20, "go two moves")
        check(True, "go move and AI reply")
        bright = bright_px(b, "boardgames-02.ppm")
        check(bright > 1000,
              "go board renders (%d px)" % bright)
        esc_to_terminal(b)
        out = b.cmd_output("echo BOARDGAMES_DONE")
        check("BOARDGAMES_DONE" in out, "shell alive")
        print("BOARDGAMES TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("BOARDGAMES TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("BOARDGAMES TEST FAILED:", e)
        sys.exit(1)
