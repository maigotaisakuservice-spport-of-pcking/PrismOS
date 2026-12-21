#!/usr/bin/env python3
"""Caption Maker test (batch 54, 99/110). Sample cues, sync display during playback, seek, add a cue, SRT save/read-back round trip, delete."""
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
                       "test-disk-captions.img")
sg.LOG = os.path.join(ROOT, "build", "boot-captions.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-captions.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-captions")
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
    for _ in range(20):
        b.key("down", 0.5)
    for _ in range(2):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Caption Maker", 20,
               "launcher picks Caption Maker")
    b.wait_for("captions: opened", 20, "enter hook")
    b.wait_for("captions: isolated app started", 30,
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
        b.wait_for(
            "captions: ready cues 3 pos 0 playing 0 "
            "current 0 text Welcome to PrismOS",
            30, "sample cues ready")
        check(True, "sample cues loaded, first shown")
        bright = bright_px(b, "captions-01.ppm")
        check(bright > 1000,
              "caption screen renders (%d px)" % bright)
        # Play: the 1-second clock advances the position
        # and the shown cue follows in sync.
        b.key("spc", 0.8)
        b.wait_for("captions: playing cues 3", 20,
                   "playback starts")
        b.wait_for(
            "captions: showing cues 3 pos 2000 "
            "playing 1 current 1 text "
            "Captions are typed by hand",
            30, "second cue shown in sync")
        check(True, "sync display follows playback")
        b.key("spc", 0.8)
        b.wait_for("captions: paused cues 3", 20, "paused")
        # Seek back to 1000 ms: first cue again.
        b.key("minus", 0.8)
        b.wait_for(
            "captions: showing cues 3 pos 1000 "
            "playing 0 current 0 text Welcome to PrismOS",
            20, "seek back shows first cue")
        check(True, "seek updates shown cue")
        # Add a cue at 1000 ms and save the SRT.
        b.key("a", 0.8)
        b.wait_for("captions: cue-input", 20, "cue input")
        b.key("shift-h", 0.4)
        for ch in "ello":
            b.key(ch, 0.4)
        b.key("ret", 0.8)
        b.wait_for("captions: cue-added cues 4 pos 1000",
                   20, "cue added")
        check(True, "cue added at position")
        b.key("s", 0.8)
        b.wait_for("captions: saved cues 4", 20, "SRT saved")
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("captions.srt" in out_ls, "captions.srt exists")
        out_cat = b.cmd_output("cat captions.srt")
        check("00:00:01,000 --> 00:00:03,000" in out_cat,
              "SRT timestamp for added cue")
        check("Hello" in out_cat, "SRT text for added cue")
        check("00:00:00,000 --> 00:00:02,000" in out_cat,
              "SRT timestamp for first cue")
        # Reopen: the SRT is read back (4 cues). The
        # guest session may be resumed, so do not wait
        # for the start line again.
        open_launcher(b)
        for _ in range(20):
            b.key("down", 0.5)
        for _ in range(2):
            b.key("right", 0.5)
        b.key("ret", 1.0)
        b.wait_for("captions: opened", 20, "reopen hook")
        b.key("l", 0.8)
        b.wait_for("captions: loaded cues 4 pos 0", 30,
                   "SRT read back")
        check(True, "SRT round trip through reopen")
        # Delete the selected (first) cue.
        b.key("d", 0.8)
        b.wait_for("captions: cue-deleted cues 3", 20,
                   "cue deleted")
        check(True, "cue deletion works")
        esc_to_terminal(b)
        out = b.cmd_output("echo CAPTIONS_DONE")
        check("CAPTIONS_DONE" in out, "shell alive")

        print("CAPTIONS TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("CAPTIONS TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("CAPTIONS TEST FAILED:", e)
        sys.exit(1)
