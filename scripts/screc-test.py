#!/usr/bin/env python3
"""Screen Recorder test (batch 44, 63/110).

Opens the recorder from the launcher (Down x14 + Right
x2), starts recording with Space, switches to Files
(F2) while recording, and waits for the automatic stop
at the 32-frame (8 second, 4 fps) limit. Then checks
rec-01.pv1 .. rec-32.pv1 exist, opens the Video app,
switches to the rec clip with Tab (must list 32
frames), and verifies the recorded screen content
renders (bright pixels) and plays.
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
                       "test-disk-screc.img")
sg.LOG = os.path.join(ROOT, "build", "boot-screc.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-screc.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-screc")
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
    for _ in range(8):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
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
        open_app(b, 14, 2, "Screen Recorder", "screc: opened")
        b.wait_for("screc: isolated app started", 30,
                   "guest running")
        b.wait_for("screc: state recording 0 frames 0", 30,
                   "initial state")
        print("ok: recorder opens stopped")
        time.sleep(1.0)
        w, h, raw = b.screendump("screc-01.ppm")
        # Start recording.
        for _ in range(10):
            b.key("spc", 1.0)
            try:
                b.wait_for("screc: started", 10,
                           "recording starts")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("recording did not start")
        print("ok: recording started")
        time.sleep(1.0)
        w, h, raw = b.screendump("screc-02-rec.ppm")
        # Red REC indicator at top right (x ~1176..1272).
        red = 0
        for yy in range(0, 40):
            base = yy * w * 3
            for xx in range(w - 130, w):
                i = base + xx * 3
                if raw[i] > 180 and raw[i + 1] < 110 and \
                        raw[i + 2] < 110:
                    red += 1
        check(red > 50,
              "REC indicator visible (%d red px)" % red)
        # Switch to Files while recording; the shell keeps
        # capturing and auto-stops at 32 frames.
        b.key("f2", 1.0)
        b.wait_for("files: isolated app started", 20,
                   "switch to Files")
        b.wait_for("screc: stopped frames 32", 90,
                   "auto-stop at 32 frames")
        print("ok: auto-stopped at 32 frames (8 s at 4 fps)")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("rec-01.pv1" in out_ls and
              "rec-32.pv1" in out_ls,
              "rec-01..32.pv1 exist in the file system")
        # Play the recording in the Video app.
        open_app(b, 1, 5, "Video", "video: clip vid 24 frames")
        b.wait_for("video: isolated app started", 30,
                   "video guest running")
        time.sleep(2.0)
        for _ in range(10):
            b.key("tab", 1.0)
            try:
                b.wait_for("video: clip rec 32 frames", 10,
                           "player switches to rec clip")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("player did not switch to rec")
        print("ok: player lists the recording (32 frames)")
        time.sleep(1.0)
        w, h, raw = b.screendump("screc-03-play.ppm")
        n = 0
        for yy in range(80, min(h, 560)):
            base = yy * w * 3
            for xx in range(200, min(w, 1100)):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 200:
                    n += 1
        check(n > 500,
              "recorded screen content renders (%d px)" % n)
        b.key("spc", 1.0)
        b.wait_for("video: play", 20, "playback starts")
        time.sleep(2.0)
        b.key("spc", 1.0)
        b.wait_for("video: pause", 20, "playback pauses")
        print("ok: recording plays and pauses")
        esc_to_terminal(b)
        out = b.cmd_output("echo SCREC_DONE")
        check("SCREC_DONE" in out, "shell alive at the end")
        print("SCREC TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("SCREC TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SCREC TEST FAILED:", e)
        sys.exit(1)
