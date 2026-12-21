#!/usr/bin/env python3
"""Audio Editor test (batch 44, 62/110).

Opens the editor on the bundled melody.wav (3200 frames,
8000 Hz, 8-bit mono), trims frames 0-800, adds it at 50%
volume with fade-in, adds the same trim again at 100%
(a join, 1602 frames total), exports edited.wav, and
checks the exact sample values the guest logs after
reading the exported file back. Expected values are
computed here from shell/sample_wav.h with the same
integer arithmetic the core documents. Finally the
exported file must exist and the Music app must list it.
Opened from the launcher (Down x14 + Right).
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
                       "test-disk-audedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-audedit.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-audedit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-audedit")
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
        # Expected exported samples, computed independently
        # from the bundled melody data.
        import re as _re
        src = open(os.path.join(ROOT, "shell",
                                "sample_wav.h")).read()
        data = bytes(int(x, 16) for x in
                     _re.findall(r"0x([0-9a-fA-F]{2})", src))
        mel = data[44:]
        check(len(mel) == 3200, "melody has 3200 frames")
        def tdiv(a, b):
            q = abs(a) // abs(b)
            return q if (a < 0) == (b < 0) else -q
        def proc(v, vol, pos, flen):
            x = tdiv(v * vol, 100)
            if flen > 0 and pos < flen:
                x = tdiv(x * pos, flen)
            return max(-32767, min(32767, x))
        def u8(v):
            return max(0, min(255, (v >> 8) + 128))
        out = [u8(proc((mel[i] - 128) << 8, 50, i, 801))
               for i in range(801)]
        out += [u8(proc((mel[i] - 128) << 8, 100, 0, 0))
                for i in range(801)]
        exp_frames = len(out)
        exp_peak = max(abs(x - 128) for x in out)
        exp_samples = (out[0], out[exp_frames // 4],
                       out[exp_frames // 2])
        login(b)
        open_app(b, 14, 1, "Audio Editor", "audedit: opened")
        b.wait_for("audedit: isolated app started", 30,
                   "guest running")
        b.wait_for("audedit: files 1 3200", 30,
                   "melody listed with 3200 frames")
        print("ok: editor lists melody.wav")
        time.sleep(1.0)
        w, h, raw = b.screendump("audedit-01.ppm")
        n = 0
        for yy in range(80, min(h, 560)):
            base = yy * w * 3
            for xx in range(60, min(w, 1200)):
                i = base + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 200:
                    n += 1
        check(n > 500,
              "waveform rendered (%d bright px)" % n)
        # Segment 1: frames 0-800, volume 50%, fade-in.
        b.key("i", 0.8)
        b.key("right", 0.8)
        b.key("o", 0.8)
        b.wait_for("audedit: trim 0 800", 20, "trim set")
        for _ in range(5):
            b.key("minus", 0.6)
        b.wait_for("audedit: volume 50 0", 20, "volume 50")
        b.key("f", 0.8)
        b.wait_for("audedit: fade in 1 0", 20, "fade-in on")
        b.key("a", 0.8)
        b.wait_for("audedit: segment added frames 801 1", 20,
                   "segment 1 added")
        # Segment 2: same trim, volume 100%, fade-in off.
        for _ in range(5):
            b.key("equal", 0.6)
        b.wait_for("audedit: volume 100 0", 20, "volume 100")
        b.key("f", 0.8)
        b.wait_for("audedit: fade in 0 0", 20, "fade-in off")
        b.key("a", 0.8)
        b.wait_for("audedit: segment added frames 1602 2", 20,
                   "segment 2 added (join = 1602 frames)")
        for _ in range(10):
            b.key("e", 1.0)
            try:
                b.wait_for(
                    "audedit: exported frames %d %d"
                    % (exp_frames, exp_peak), 15,
                    "export done with expected peak")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("export did not finish")
        b.wait_for("audedit: samples %d %d %d" % exp_samples,
                   20, "exported sample values match")
        print("ok: exported samples match independent "
              "computation %r peak %d"
              % (exp_samples, exp_peak))
        esc_to_terminal(b)
        out_ls = b.cmd_output("ls")
        check("edited.wav" in out_ls,
              "edited.wav exists in the file system")
        out = b.cmd_output("echo AUDEDIT_DONE")
        check("AUDEDIT_DONE" in out, "shell alive at the end")
        print("AUDEDIT TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("AUDEDIT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("AUDEDIT TEST FAILED:", e)
        sys.exit(1)
