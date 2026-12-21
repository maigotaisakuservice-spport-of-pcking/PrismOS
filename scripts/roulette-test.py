#!/usr/bin/env python3
"""Roulette test (batch 56, 108/110). Candidate addition, three draws with picks among candidates, history recorded and saved to roulette.txt."""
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
                       "test-disk-roulette.img")
sg.LOG = os.path.join(ROOT, "build", "boot-roulette.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-roulette.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-roulette")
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
    for _ in range(5):
        b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: Roulette", 20,
               "launcher picks Roulette")
    b.wait_for("roulette: opened", 20, "enter hook")
    b.wait_for("roulette: isolated app started", 30,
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
        ROOT, "build", "boot-roulette.log"),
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
        b.wait_for("roulette: ready count 4 draws 0",
                   30, "roulette ready")
        bright = bright_px(b, "roulette-01.ppm")
        check(bright > 1000,
              "roulette renders (%d px)" % bright)
        # Add a candidate.
        b.key("a", 0.8)
        b.wait_for("roulette: add mode", 20, "add mode")
        for ch in "Eve":
            b.key(ch.lower(), 0.3)
        b.key("ret", 0.8)
        b.wait_for("roulette: added count 5",
                   20, "candidate added")
        check(True, "candidate addition works")
        # Draw three times; each pick must be a candidate.
        for i in range(3):
            b.key("spc", 0.8)
            b.wait_for("roulette: drawn count 5 draws %d"
                       % (i + 1), 20, "draw %d" % (i + 1))
        m = re.findall(r"roulette: drawn .* pick (\w+)",
                       bootlog())
        check(len(m) >= 3 and
              all(p in ("Alice", "Bob", "Carol", "Dave",
                        "Eve", "eve") for p in m[-3:]),
              "picks are candidates: %r" % (m[-3:],))
        b.wait_for("history 3", 20, "history recorded")
        check(True, "draw and history work")
        esc_to_terminal(b)
        out = b.cmd_output("cat roulette.txt")
        check("name eve" in out and "draws 3" in out
              and "hist " in out,
              "candidates and history saved: %r" % out[:160])
        out = b.cmd_output("echo ROULETTE_DONE")
        check("ROULETTE_DONE" in out, "shell alive")
        print("ROULETTE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("ROULETTE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("ROULETTE TEST FAILED:", e)
        sys.exit(1)
