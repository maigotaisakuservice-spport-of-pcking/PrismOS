#!/usr/bin/env python3
"""Photo Adjust test (batch 45, 67/110).

Opens prism.bmp, checks brightness raises the
measured channel means, the gray filter
equalizes them, rotate/crop change dimensions,
then saves adjusted.bmp and verifies it opens
gray in the Photos app.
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
                       "test-disk-photoedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-photoedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-photoedit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-photoedit")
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

def open_app(b, downs, rights, name, opened):
    open_launcher(b)
    for _ in range(downs):
        b.key("down", 0.5)
    for _ in range(rights):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: " + name, 20,
               "launcher picks " + name)
    b.wait_for(opened, 20, "enter hook")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    # Some apps (Photos) keep Esc for their own list;
    # F1 switches straight to the terminal.
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def count_red(raw, w, h):
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
            if raw[i] > 180 and raw[i + 1] < 90 and \
                    raw[i + 2] < 90:
                n += 1
    return n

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
        open_app(b, 15, 0, "Photo Adjust",
                 "photoedit: opened")
        b.wait_for("photoedit: isolated app started", 30,
                   "guest running")
        b.wait_for("photoedit: state loaded 1 size 32x32",
                   30, "photo auto-opened")
        import re
        def last_mean():
            for _ in range(30):
                log = open(os.path.join(
                    ROOT, "build", "boot-photoedit.log"),
                    "rb").read().decode("utf-8", "replace")
                m = re.findall(r"photoedit: state loaded 1 "
                               r"size (\d+)x(\d+) mean "
                               r"(\d+),(\d+),(\d+)", log)
                if m:
                    return tuple(int(v) for v in m[-1])
                time.sleep(1.0)
            raise Failure("no mean in log")
        w0, h0, r0, g0, b0 = last_mean()
        print("ok: original mean RGB %d,%d,%d" % (r0, g0, b0))
        for _ in range(5):
            b.key("right", 0.8)
        b.wait_for("bright 50", 60, "brightness keys")
        _, _, r1, g1, b1 = last_mean()
        check(r1 > r0 and g1 > g0,
              "brightness raises mean %d,%d -> %d,%d"
              % (r0, g0, r1, g1))
        b.key("f", 0.8)
        b.wait_for("filter 1", 60, "gray filter key")
        _, _, r2, g2, b2 = last_mean()
        check(abs(r2 - g2) <= 1 and abs(g2 - b2) <= 1,
              "gray filter equalizes means %d,%d,%d"
              % (r2, g2, b2))
        b.key("t", 0.8)
        b.wait_for("photoedit: rotated", 30, "rotated")
        b.key("c", 0.8)
        b.wait_for("size 24x24", 60, "crop key")
        w3, h3, _, _, _ = last_mean()
        check((w3, h3) == (24, 24),
              "crop 75%% gives 24x24 (%dx%d)" % (w3, h3))
        b.key("2", 0.5)
        b.key("right", 0.5)
        b.key("3", 0.5)
        b.key("left", 0.5)
        b.key("4", 0.5)
        b.key("right", 0.5)
        time.sleep(1.0)
        w, h, raw = b.screendump("photoedit-01.ppm")
        b.key("s", 1.0)
        b.wait_for("photoedit: saved adjusted.bmp", 30,
                   "adjusted saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("adjusted.bmp" in out_ls, "adjusted.bmp exists")
        open_app(b, 1, 0, "Photos",
                 "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        b.key("right", 0.8)
        time.sleep(1.0)
        w, h, raw = b.screendump("photoedit-02-photos.ppm")
        gray = 0
        total = 0
        for yy in range(80, min(h, 650)):
            base = yy * w * 3
            for xx in range(80, min(w, 1150)):
                j = base + xx * 3
                total += 1
                if abs(raw[j] - raw[j + 1]) <= 2 and \
                        abs(raw[j + 1] - raw[j + 2]) <= 2:
                    gray += 1
        check(gray > total // 2,
              "adjusted image opens in Photos and is gray "
              "(%d/%d gray px)" % (gray, total))
        esc_to_terminal(b)
        out = b.cmd_output("echo PHOTOEDIT_DONE")
        check("PHOTOEDIT_DONE" in out, "shell alive at the end")
        print("PHOTOEDIT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PHOTOEDIT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("PHOTOEDIT TEST FAILED:", e)
        sys.exit(1)
