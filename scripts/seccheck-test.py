#!/usr/bin/env python3
"""Security Check test (110-app program batch 40).
Opened from the launcher (Down x11, Right x4).

Admin flow: the 16 measured items render with grade
counts, scrolling works, copy logs, saving over an
existing security-check.txt asks first (cancel keeps the
old file, confirm overwrites it), and the saved report
contains graded items and no secrets. Then a guest
session is refused (admin only) and the refusal is
logged."""
import importlib.util
import os
import re
import sys
import time
HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, HERE)
def _load(name, fname):
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod
ai = _load("appisolation_test", "appisolation-test.py")
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build", "test-disk-seccheck.img")
sg.LOG = os.path.join(ROOT, "build", "boot-seccheck.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-seccheck.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-seccheck")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)
def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)
    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click():
        b.hmp("mouse_button 1"); time.sleep(1.2)
        b.hmp("mouse_button 0"); time.sleep(0.5)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy)); time.sleep(0.5)
    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)
def open_app(b):
    for _ in range(3):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8, "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")
    for _ in range(11):
        b.key("down", 0.6)
    for _ in range(4):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Security Check", 20,
               "launcher picks Security Check")
    b.wait_for("seccheck: opened", 20, "enter hook")
def bright_px(b, name):
    w, h, raw = b.screendump(name)
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
            if raw[i] + raw[i+1] + raw[i+2] > 330:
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
        # Extra user so the guest login can be chosen later.
        b.send("user add bob")
        b.wait_for("New PIN: ", 20, "new user PIN prompt")
        b.send("5678")
        b.wait_for("Confirm PIN: ", 20, "confirm PIN prompt")
        b.send("5678")
        b.wait_for("User added: bob", 20, "user added")
        b.cmd_output("sync")
        print("ok: installed with admin PIN and a user")
    finally:
        b.stop()
    b = sg.Boot()
    attach_mouse(b)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("")
        b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 30, "admin login")
        b.cmd_output("echo OLDREPORT > security-check.txt")
        open_app(b)
        b.wait_for("seccheck: isolated app started", 30,
                   "guest running")
        b.wait_for("seccheck: rows=16", 20, "16 items")
        time.sleep(1.0)
        check(bright_px(b, "seccheck-01.ppm") > 200,
              "Security Check renders")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        m = re.findall(
            r"seccheck: rows=16 ok=(\d+) warn=(\d+) "
            r"bad=(\d+) unknown=(\d+)", seg)
        check(bool(m), "grade counts logged (%r)" % (m[-1:] or None))
        total = sum(int(x) for x in m[-1])
        check(total == 16, "grade counts sum to 16 (%d)" % total)
        # Scroll to the last items and back.
        for _ in range(15):
            b.key("down", 0.4)
        time.sleep(0.8)
        check(bright_px(b, "seccheck-02-scrolled.ppm") > 200,
              "scrolled list renders")
        for _ in range(15):
            b.key("up", 0.3)
        # Copy.
        b.key("c", 1.0)
        b.wait_for("seccheck: copied", 20, "copy to clipboard")
        check(True, "report copied")
        # Save over the seeded file: cancel first.
        b.key("s", 1.0)
        time.sleep(0.8)
        b.screendump("seccheck-03-confirm.ppm")
        b.key("n", 1.0)
        b.wait_for("seccheck: save cancelled", 20,
                   "overwrite cancelled")
        # Save again and confirm the overwrite.
        b.key("s", 1.0)
        time.sleep(0.8)
        b.key("y", 1.0)
        b.wait_for("seccheck: report saved", 20,
                   "report saved after confirm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat security-check.txt")
        check("OLDREPORT" not in out,
              "old report overwritten: %r" % out[:80])
        check("Security Check report" in out,
              "report header present: %r" % out[:80])
        check("PIN policy" in out,
              "PIN policy item in report")
        check("Screen auto-lock" in out,
              "auto-lock item in report (honest unknown)")
        check("[OK]" in out or "[warn]" in out or
              "[fix]" in out or "[?]" in out,
              "graded lines in report")
        check("1234" not in out and "5678" not in out,
              "no PINs in report")
        b.cmd_output("sync")
        out = b.cmd_output("echo SECCHECK_DONE")
        check("SECCHECK_DONE" in out, "shell alive at the end")
    finally:
        b.stop()
    # Guest session: admin only, refusal logged.
    b = sg.Boot()
    attach_mouse(b)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("guest")
        b.wait_for("Welcome, guest.", 30, "guest login")
        open_app(b)
        b.wait_for("seccheck: denied (not admin)", 20,
                   "guest refused")
        check(True, "guest refused (admin only)")
        time.sleep(0.8)
        b.screendump("seccheck-04-guest-denied.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo GUEST_DONE")
        check("GUEST_DONE" in out, "shell alive after refusal")
        print("SECCHECK TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("SECCHECK TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SECCHECK TEST FAILED:", e)
        sys.exit(1)
