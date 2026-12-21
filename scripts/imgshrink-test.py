#!/usr/bin/env python3
"""Image Compressor test (batch 45, 66/110).

Compresses prism.bmp to PNG losslessly and checks the measured size really drops, then checks quality (color-depth) plus scaling shrinks it further.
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
                       "test-disk-imgshrink.img")
sg.LOG = os.path.join(ROOT, "build", "boot-imgshrink.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-imgshrink.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-imgshrink")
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
        open_app(b, 14, 5, "Image Compressor",
                 "imgshrink: opened")
        b.wait_for("imgshrink: isolated app started", 30,
                   "guest running")
        b.wait_for("imgshrink: state files", 30,
                   "list scanned")
        # prism.bmp (3126 B) at lossless quality, 100%:
        # PNG must already be smaller. Then stronger
        # settings must shrink further.
        b.key("ret", 1.5)
        b.wait_for("imgshrink: shrunk prism.bmp 3126 ->",
                   30, "lossless shrink runs")
        import re as _re
        for _ in range(90):
            time.sleep(1.0)
            log0 = open(os.path.join(
                ROOT, "build", "boot-imgshrink.log"),
                "rb").read().decode("utf-8", "replace")
            if _re.search(r"-> \d+ pct", log0):
                break
        # Parse the measured sizes from the log.
        import re
        log = open(os.path.join(ROOT, "build",
                                "boot-imgshrink.log"),
                   "rb").read().decode("utf-8", "replace")
        # The trailing pct digits can lag in the serial
        # stream; the two measured sizes are what matter.
        m = re.findall(r"imgshrink: shrunk prism\.bmp "
                       r"(\d+) -> (\d+) pct", log)
        check(len(m) >= 1, "measured sizes logged %r" % m)
        orig, new = int(m[-1][0]), int(m[-1][1])
        pct = (orig - new) * 100 // orig
        check(new < orig and pct > 0,
              "lossless PNG smaller: %d -> %d B (%d%%)"
              % (orig, new, pct))
        # Quality down (6 bits) + scale 50%: even smaller.
        # Selection may have moved after rescan; go to top
        # and pick prism.bmp again (first entry).
        w, h, raw = b.screendump("imgshrink-00.ppm")
        for _ in range(4):
            b.key("up", 0.5)
        b.key("q", 1.0)
        b.wait_for("imgshrink: state files 2 bits 6",
                   30, "quality key")
        for _ in range(10):
            b.key("z", 1.0)
            try:
                b.wait_for("scale 50", 5, "scale key")
                break
            except sg.SettingsGuiTestFailure:
                continue
        b.key("ret", 2.0)
        time.sleep(3.0)
        w, h, raw = b.screendump("imgshrink-02.ppm")
        # Verify the on-disk size from the shell (the
        # serial log can lag behind the screen).
        esc_to_terminal(b)
        out_wc = b.cmd_output("run wc.elf prism-small.png")
        m2 = re.search(r"wc: (\d+) (\d+) (\d+)", out_wc)
        check(m2 is not None, "wc output %r" % out_wc[:120])
        new2 = int(m2.group(3))
        check(new2 < new,
              "quality+scale shrinks further: %d -> %d B"
              % (new, new2))
        out_ls = b.cmd_output("ls")
        check("prism-small.png" in out_ls,
              "prism-small.png exists")
        out = b.cmd_output("echo IMGSHRINK_DONE")
        check("IMGSHRINK_DONE" in out, "shell alive at the end")
        print("IMGSHRINK TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("IMGSHRINK TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("IMGSHRINK TEST FAILED:", e)
        sys.exit(1)
