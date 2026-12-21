"""Media Library test (batch 46, 70/110).

Scans built-in media, checks classification counts,
filters by category, searches by name, previews an
image and plays a WAV episode file.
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
                       "test-disk-tagedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-medialib.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-tagedit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-tagedit")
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
_orig_popen = sg.subprocess.Popen
def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        args = list(args) + ["-device", "sb16,audiodev=snd0",
                             "-audiodev", "none,id=snd0"]
    return _orig_popen(args, **kw)
sg.subprocess.Popen = _popen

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
        open_app(b, 15, 3, "Media Library",
                 "medialib: opened")
        b.wait_for("medialib: isolated app started", 30,
                   "guest running")
        b.wait_for("medialib: state total", 30, "scan done")
        import re
        log = open(os.path.join(
            ROOT, "build", "boot-medialib.log"),
            "rb").read().decode("utf-8", "replace")
        m = re.findall(
            r"medialib: state total (\d+) image (\d+) "
            r"audio (\d+) video (\d+) bytes (\d+)", log)
        check(m, "state line present")
        total, img, aud, vid, byts = \
            tuple(int(v) for v in m[-1])
        check(total == img + aud + vid and img > 0
              and aud > 0 and vid > 0 and byts > 0,
              "classified %d media (image %d audio %d "
              "video %d, %d bytes)"
              % (total, img, aud, vid, byts))
        # Search for melody, then play it.
        b.key("tab", 0.8)
        for ch in "melody":
            b.key(ch, 0.35)
        b.key("tab", 0.8)
        b.key("ret", 1.0)
        b.wait_for("medialib: playing audio", 30,
                   "wav plays from library")
        print("ok: search + WAV playback")
        # Clear search, filter to images, preview first.
        b.key("tab", 0.8)
        for _ in range(6):
            b.key("backspace", 0.35)
        b.key("tab", 0.8)
        b.key("f2", 0.8)
        b.key("ret", 1.0)
        b.wait_for("medialib: preview image", 30,
                   "image preview")
        print("ok: image filter + preview")
        # Filter to video and preview a frame.
        b.key("f2", 0.8)
        b.key("f2", 0.8)
        b.key("ret", 1.0)
        b.wait_for("medialib: preview video", 30,
                   "video preview")
        print("ok: video filter + frame preview")
        esc_to_terminal(b)
        out = b.cmd_output("echo MEDIALIB_DONE")
        check("MEDIALIB_DONE" in out, "shell alive at the end")
        print("MEDIALIB TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("MEDIALIB TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("MEDIALIB TEST FAILED:", e)
        sys.exit(1)
