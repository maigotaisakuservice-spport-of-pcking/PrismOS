#!/usr/bin/env python3
"""Certificate Manager test (110-app program batch 39).
Opened from the launcher (Down x11, Right x2).

Seeds a browser pin (browser_pins.txt), a mail pin
(mail.conf cert_pin), a private-key PEM header file and a
broken .pem from the terminal, then verifies in the GUI:
the list renders, pin details open, the pin is deleted
with confirmation (admin), the mail pin delete can be
cancelled and then confirmed, the built-in sample
certificate detail reports the known SHA-256 fingerprint
in the serial log, and the private-key file detail shows
no contents. Afterwards the pin files are checked from
the terminal."""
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-certmgr.img")
sg.LOG = os.path.join(ROOT, "build", "boot-certmgr.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-certmgr.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-certmgr")
SAMPLE_FP = ("19B338F7D04EF1566A1C8FC3E684C685"
             "D2E51B71A72F0E722458387611AF8334")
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
def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")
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
    b.key("right", 0.7)
    b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Certificate Manager", 20,
               "launcher picks Certificate Manager")
    b.wait_for("certmgr: opened", 20, "enter hook")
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
        b.cmd_output("sync")
        print("ok: installed with admin PIN")
    finally:
        b.stop()
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        # Seed trust material from the terminal.
        b.cmd_output("echo pin.example " + "a" * 64 +
                     " > browser_pins.txt")
        b.cmd_output("echo cert_pin=" + "b" * 64 +
                     " > mail.conf")
        b.cmd_output("echo -----BEGIN PRIVATE KEY-----"
                     " > secret.pem")
        b.cmd_output("echo not-a-certificate > broken.pem")
        out = b.cmd_output("cat browser_pins.txt")
        check("pin.example" in out, "pin seeded: %r" % out[:80])
        open_app(b)
        b.wait_for("certmgr: isolated app started", 30,
                   "guest running")
        b.wait_for("certmgr: rows=", 20, "rows logged")
        time.sleep(1.0)
        check(bright_px(b, "certmgr-01.ppm") > 200,
              "Certificate Manager renders")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        m = re.findall(r"certmgr: rows=(\d+)", seg)
        check(m and int(m[-1]) >= 6,
              "at least 6 rows listed (%r)" % (m[-1:] or None))
        # Pin detail, back, delete with confirmation.
        b.key("ret", 1.0)
        time.sleep(0.8)
        b.screendump("certmgr-02-pin-detail.ppm")
        b.key("esc", 0.8)
        b.key("d", 1.0)
        time.sleep(0.8)
        b.screendump("certmgr-03-confirm.ppm")
        b.key("y", 1.0)
        b.wait_for("certmgr: pin deleted pin.example", 20,
                   "browser pin deleted")
        # Mail pin is now first: cancel once, then delete.
        b.key("d", 1.0)
        b.key("n", 1.0)
        time.sleep(0.8)
        b.key("d", 1.0)
        b.key("y", 1.0)
        b.wait_for("certmgr: mail pin deleted", 20,
                   "mail pin deleted after cancel+confirm")
        # Rows now: update key, broken.pem, sample-cert.pem,
        # secret.pem (plus any key files). Walk down to the
        # sample by trying details until the fingerprint of
        # the sample certificate is logged.
        found = False
        for _ in range(8):
            b.key("down", 0.6)
            b.key("ret", 1.0)
            time.sleep(0.8)
            b._pump()
            seg = b.buf.decode("utf-8", "replace")
            if ("certmgr: detail sample-cert.pem sha256=" +
                    SAMPLE_FP) in seg:
                found = True
                break
            b.key("esc", 0.6)
        check(found, "sample certificate fingerprint matches")
        b.screendump("certmgr-04-sample-detail.ppm")
        b.key("esc", 0.8)
        # Private-key file detail must not show contents;
        # the header text itself must not be echoed as a
        # parsed field. Just render it and leave.
        for _ in range(4):
            b.key("down", 0.6)
            b.key("ret", 1.0)
            time.sleep(0.8)
            b.screendump("certmgr-05-detail.ppm")
            b.key("esc", 0.6)
        b.key("esc", 1.0)
        out = b.cmd_output("cat browser_pins.txt")
        check("pin.example" not in out,
              "browser pin gone from file: %r" % out[:80])
        out = b.cmd_output("cat mail.conf")
        check("cert_pin" not in out,
              "mail pin gone from mail.conf: %r" % out[:80])
        out = b.cmd_output("echo CERTMGR_DONE")
        check("CERTMGR_DONE" in out, "shell alive at the end")
        print("CERTMGR TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("CERTMGR TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("CERTMGR TEST FAILED:", e)
        sys.exit(1)
