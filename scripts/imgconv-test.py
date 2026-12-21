#!/usr/bin/env python3
"""Image Batch Convert test (batch 45, 65/110).

Marks prism.bmp, converts BMP to PNG at 50% (16x16), then decodes the PNG back to BMP and verifies the converted BMP opens in the Photos app.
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
                       "test-disk-imgconv.img")
sg.LOG = os.path.join(ROOT, "build", "boot-imgconv.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-imgconv.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-imgconv")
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
        open_app(b, 14, 4, "Image Batch Convert",
                 "imgconv: opened")
        b.wait_for("imgconv: isolated app started", 30,
                   "guest running")
        b.wait_for("imgconv: state files", 30, "list scanned")
        # Mark all (prism.bmp), convert BMP -> PNG at 50%.
        b.key("a", 0.8)
        b.key("z", 0.5)
        b.key("z", 0.5)
        b.key("ret", 1.5)
        b.wait_for("imgconv: converted prism.bmp -> "
                   "prism-conv.png 16x16", 30,
                   "bmp to png resized")
        b.wait_for("imgconv: done ok 1 ng 0", 30,
                   "batch done")
        print("ok: prism.bmp converted to 16x16 PNG")
        # Rescan, mark the PNG, convert back to BMP so it
        # can be opened in Photos. Format cycle PNG->PPM
        # ->BMP, scale back to 100% (two more Z presses).
        b.key("r", 0.8)
        # Unmark prism.bmp, then mark the PNG (list order:
        # bmp first, then png).
        b.key("spc", 0.5)
        b.key("down", 0.5)
        b.key("spc", 0.5)
        b.key("f", 0.5)
        b.key("f", 0.5)
        b.key("z", 0.5)
        b.key("z", 0.5)
        b.key("ret", 1.5)
        b.wait_for("imgconv: converted prism-conv.png -> "
                   "prism-conv-conv.bmp 16x16", 30,
                   "png back to bmp")
        print("ok: PNG decoded and converted back to BMP")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("prism-conv.png" in out_ls and
              "prism-conv-conv.bmp" in out_ls,
              "converted files exist")
        # The converted BMP opens in Photos (non-blank).
        open_app(b, 1, 0, "Photos",
                 "photos: isolated app started")
        time.sleep(1.5)
        b.key("ret", 1.0)
        # Order: prism.bmp, prism-conv-conv.bmp.
        b.key("right", 0.8)
        time.sleep(1.0)
        w, h, raw = b.screendump("imgconv-01-photos.ppm")
        n = 0
        for yy in range(60, min(h, 700)):
            base = yy * w * 3
            for xx in range(60, min(w, 1200)):
                j = base + xx * 3
                if raw[j] + raw[j + 1] + raw[j + 2] > 330:
                    n += 1
        check(n > 1000,
              "converted BMP opens in Photos (%d bright px)"
              % n)
        esc_to_terminal(b)
        out = b.cmd_output("echo IMGCONV_DONE")
        check("IMGCONV_DONE" in out, "shell alive at the end")
        print("IMGCONV TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("IMGCONV TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("IMGCONV TEST FAILED:", e)
        sys.exit(1)
