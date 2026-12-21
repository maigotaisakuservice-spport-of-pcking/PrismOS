#!/usr/bin/env python3
"""Video Editor test (batch 44, 61/110).

Opens the editor on the bundled PV1 clip (vid-*.pv1,
24 frames), trims two segments (frames 1-3 and 5-7),
adds both to the timeline (a join), exports edit-*.pv1
(6 frames), then opens the Video app, switches to the
edit clip with Tab and plays it. The exported clip must
be listed by the player with exactly 6 frames and the
edit-01.pv1 file must exist in the file system.
Opened from the launcher (Down x14 for the editor,
Down + Right x5 for Video).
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
                       "test-disk-videdit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-videdit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-videdit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-videdit")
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
        open_app(b, 14, 0, "Video Editor", "videdit: opened")
        b.wait_for("videdit: isolated app started", 30,
                   "guest running")
        b.wait_for("videdit: clips 1 24", 30,
                   "bundled clip listed with 24 frames")
        print("ok: editor lists the bundled PV1 clip")
        time.sleep(1.0)
        w, h, raw = b.screendump("videdit-01.ppm")
        n = 0
        for yy in range(80, min(h, 460)):
            base = yy * w * 3
            for xx in range(300, min(w, 1100)):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 200:
                    n += 1
        check(n > 500,
              "preview frame rendered (%d bright px)" % n)
        # Segment 1: frames 1-3.
        b.key("i", 0.8)
        b.key("right", 0.8)
        b.key("right", 0.8)
        b.key("o", 0.8)
        b.wait_for("videdit: trim 0 2", 20, "trim 1 set")
        b.key("a", 0.8)
        b.wait_for("videdit: segment added frames 3 1", 20,
                   "segment 1 added")
        # Segment 2: frames 5-7 (cursor is at frame 3).
        b.key("right", 0.8)
        b.key("right", 0.8)
        b.key("i", 0.8)
        b.key("right", 0.8)
        b.key("right", 0.8)
        b.key("o", 0.8)
        b.wait_for("videdit: trim 4 6", 20, "trim 2 set")
        b.key("a", 0.8)
        b.wait_for("videdit: segment added frames 6 2", 20,
                   "segment 2 added (join = 6 frames)")
        # Export (retry is harmless: same files rewritten).
        for _ in range(10):
            b.key("e", 1.0)
            try:
                b.wait_for("videdit: exported frames 6 2", 15,
                           "export done")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("export did not finish")
        print("ok: exported 6 joined frames to edit-*.pv1")
        esc_to_terminal(b)
        out = b.cmd_output("ls")
        check("edit-01.pv1" in out and "edit-06.pv1" in out,
              "edit-01..06.pv1 exist in the file system")
        # Play the exported clip in the Video app.
        open_app(b, 1, 5, "Video", "video: clip vid 24 frames")
        b.wait_for("video: isolated app started", 30,
                   "video guest running")
        time.sleep(2.0)
        for _ in range(10):
            b.key("tab", 1.0)
            try:
                b.wait_for("video: clip edit 6 frames", 10,
                           "player switches to the edit clip")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("player did not switch clips")
        print("ok: player lists the exported clip (6 frames)")
        time.sleep(1.0)
        w, h, raw = b.screendump("videdit-02-play.ppm")
        n = 0
        for yy in range(80, min(h, 560)):
            base = yy * w * 3
            for xx in range(200, min(w, 1100)):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 200:
                    n += 1
        check(n > 500,
              "exported frame renders in player (%d px)" % n)
        b.key("spc", 1.0)
        b.wait_for("video: play", 20, "playback starts")
        time.sleep(2.0)
        b.key("spc", 1.0)
        b.wait_for("video: pause", 20, "playback pauses")
        print("ok: exported clip plays and pauses")
        esc_to_terminal(b)
        out = b.cmd_output("echo VIDEDIT_DONE")
        check("VIDEDIT_DONE" in out, "shell alive at the end")
        print("VIDEDIT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("VIDEDIT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("VIDEDIT TEST FAILED:", e)
        sys.exit(1)
