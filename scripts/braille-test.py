#!/usr/bin/env python3
"""Braille Converter test (batch 53, 98/110).

Opens the sample sentence and checks the serial
log cell masks against independently computed
Japanese braille values, types kana through the
IME bridge, edits to letters/digits, verifies the
round-trip text matches, and saves braille.txt.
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
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-braille.img")
sg.LOG = os.path.join(ROOT, "build", "boot-braille.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-braille.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-braille")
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

def open_braille(b):
    open_launcher(b)
    for _ in range(20):
        b.key("down", 0.5)
    b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Braille Converter", 20,
               "launcher picks Braille Converter")
    b.wait_for("braille: opened", 20, "enter hook")
    b.wait_for("braille: isolated app started", 30,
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
        open_braille(b)
        # Sample: kyouha tenkidesu. Masks computed
        # from dot numbers (dot1=1 .. dot6=32):
        # yoon=8, ko=42, u=9, ha=37, blank=0, te=31,
        # n=52, ki=35, dakuten=16, te=31, su=57,
        # full stop=50.
        b.wait_for(
            "braille: ready cells 12 masks "
            "8,42,9,37,0,31,52,35,16,31,57,50 "
            "unsupported 0 match 1 back "
            "きょうは てんきです。",
            30, "sample conversion exact")
        check(True, "sample cells exact, round trip matches")
        time.sleep(1.0)
        w, h, raw = b.screendump("braille-01.ppm")
        bright = 0
        for yy in range(80, min(h, 650)):
            base = yy * w * 3
            for xx in range(80, min(w, 1150)):
                j = base + xx * 3
                if raw[j] + raw[j+1] + raw[j+2] > 330:
                    bright += 1
        check(bright > 1000,
              "braille cells render (%d px)" % bright)
        # Clear, then kana through the IME bridge.
        b.key("f3", 0.8)
        b.wait_for("braille: cleared cells 0", 20,
                   "cleared")
        b.key("f9", 0.8)
        b.key("k", 0.4)
        b.key("a", 0.4)
        b.key("ret", 0.8)
        b.wait_for(
            "braille: edited cells 1 masks 33 "
            "unsupported 0 match 1 back か",
            20, "IME kana input converts")
        check(True, "IME input ka -> cell 33")
        b.key("f9", 0.6)
        b.key("backspace", 0.6)
        b.wait_for("braille: edited cells 0", 20,
                   "backspace deletes")
        # Letters and digits: A1 abc = foreign(48),
        # capital(32), a(1), number(60), 1(1),
        # blank, foreign, a, b(3), c(9).
        b.key("shift-a", 0.5)
        b.key("1", 0.5)
        b.wait_for(
            "braille: edited cells 5 masks 48,32,1,60,1 "
            "unsupported 0 match 1 back A1",
            20, "capital and digit conversion")
        check(True, "A1 cells exact")
        b.key("spc", 0.5)
        for ch in "abc":
            b.key(ch, 0.4)
        b.wait_for(
            "braille: edited cells 10 masks "
            "48,32,1,60,1,0,48,1,3,9 "
            "unsupported 0 match 1 back A1 abc",
            20, "letter run conversion")
        check(True, "A1 abc cells exact, round trip matches")
        # Sample restore, then back to the edited text
        # is not kept; save the sample instead.
        b.key("f2", 0.8)
        b.wait_for("braille: sample cells 12", 20,
                   "sample restored")
        b.key("f6", 1.0)
        b.wait_for(
            "braille: saved cells 12 masks "
            "8,42,9,37,0,31,52,35,16,31,57,50",
            20, "saved")
        check(True, "braille.txt saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("braille.txt" in out_ls, "braille.txt exists")
        out_cat = b.cmd_output("cat braille.txt")
        check("きょうは てんきです。" in out_cat,
              "saved original text present")
        check("1: 4" in out_cat,
              "saved dot numbers present")
        check("12: 2-5-6" in out_cat,
              "saved last cell dots present")
        out = b.cmd_output("echo BRAILLE_DONE")
        check("BRAILLE_DONE" in out, "shell alive")
        print("BRAILLE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("BRAILLE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("BRAILLE TEST FAILED:", e)
        sys.exit(1)
