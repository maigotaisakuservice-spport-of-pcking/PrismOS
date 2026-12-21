#!/usr/bin/env python3
"""Icon / Pixel Editor test (batch 47, 72/110).

Paints and flood-fills, saves icon.ico, clears,
reloads and checks the pixel checksum returns,
then saves PNG/BMP and reloads the PNG.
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
                       "test-disk-pixeledit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-pixeledit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-pixeledit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-pixeledit")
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
        open_app(b, 15, 5, "Icon / Pixel Editor",
                 "pixeledit: opened")
        b.wait_for("pixeledit: isolated app started", 30,
                   "guest running")
        b.wait_for("pixeledit: ready size 32", 30,
                   "default canvas")
        import re
        def last_state(tag):
            for _ in range(30):
                log = open(os.path.join(
                    ROOT, "build", "boot-pixeledit.log"),
                    "rb").read().decode("utf-8", "replace")
                m = re.findall(r"pixeledit: " + tag +
                               r" size (\d+) painted (\d+) "
                               r"sum (-?\d+)", log)
                if m:
                    return tuple(int(v) for v in m[-1])
                time.sleep(1.0)
            raise Failure("no state for " + tag)
        # Paint a few pixels and flood-fill the inside.
        for _ in range(4):
            b.key("right", 0.4)
        for _ in range(4):
            b.key("down", 0.4)
        b.key("spc", 0.6)
        b.key("c", 0.5)
        b.key("right", 0.4)
        b.key("f", 0.8)
        b.wait_for("pixeledit: filled size 32", 30,
                   "flood fill")
        _, painted, _ = last_state("filled")
        check(painted > 800,
              "fill painted the inside (%d px)" % painted)
        time.sleep(1.0)
        w, h, raw = b.screendump("pixeledit-01.ppm")
        b.key("s", 1.0)
        b.wait_for("pixeledit: saved ico", 30, "ico saved")
        _, _, saved_sum = last_state("saved ico")
        b.key("x", 0.8)
        b.wait_for("pixeledit: cleared size 32 painted 0",
                   30, "cleared")
        b.key("o", 1.0)
        b.wait_for("pixeledit: loaded ico", 30, "ico loaded")
        lsize, lpainted, load_sum = last_state("loaded ico")
        check(lsize == 32 and load_sum == saved_sum,
              "ico reload restores pixels (sum %d == %d)"
              % (load_sum, saved_sum))
        # Eyedropper + eraser paths.
        b.key("i", 0.5)
        b.key("e", 0.5)
        b.key("spc", 0.6)
        b.wait_for("pixeledit: painted", 30, "eraser paint")
        b.key("p", 1.0)
        b.wait_for("pixeledit: saved png", 30, "png saved")
        b.key("b", 1.0)
        b.wait_for("pixeledit: saved bmp", 30, "bmp saved")
        b.key("x", 0.8)
        b.key("n", 1.0)
        b.wait_for("pixeledit: loaded image size 32", 30,
                   "png reloaded")
        _, rpainted, _ = last_state("loaded image")
        check(rpainted == 1024,
              "png reload is opaque 32x32 (%d)" % rpainted)
        # Size switch keeps working.
        b.key("z", 0.8)
        b.wait_for("pixeledit: resized size 48", 30,
                   "resize to 48")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        for name in ("icon.ico", "icon.png", "icon.bmp"):
            check(name in out_ls, name + " exists")
        out = b.cmd_output("echo PIXELEDIT_DONE")
        check("PIXELEDIT_DONE" in out, "shell alive")
        print("PIXELEDIT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PIXELEDIT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("PIXELEDIT TEST FAILED:", e)
        sys.exit(1)
