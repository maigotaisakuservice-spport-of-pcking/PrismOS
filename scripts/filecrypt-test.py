#!/usr/bin/env python3
"""File Encryption test (110-app program batch 38).
Opened from the launcher (Down x11)."""
import importlib.util
import os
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-filecrypt.img")
sg.LOG = os.path.join(ROOT, "build", "boot-filecrypt.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-filecrypt.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-filecrypt")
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
    b.key("ret", 1.0)
    b.wait_for("launcher: File Encryption", 20, "launcher picks File Encryption")
    b.wait_for("filecrypt: opened", 20, "enter hook")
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
        b.cmd_output("echo topsecretdata > secret.txt")
        open_app(b)
        b.wait_for("guisess: session started for app-filecrypt.elf", 30, "session started")
        b.wait_for("filecrypt: isolated app started", 30, "guest running")
        b.wait_for("filecrypt: rows=", 20, "ready log")
        time.sleep(1.0)
        check(bright_px(b, "filecrypt-01.ppm") > 200, "File Encryption renders")
        # Encrypt secret.txt (first row, name order).
        b.key("e", 1.0)
        b.type_gui("filepass1")
        b.key("ret", 0.8)
        b.type_gui("filepass1")
        b.key("ret", 1.0)
        b.wait_for("filecrypt: encrypted", 60, "encrypt")
        b.screendump("filecrypt-02.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("ls")
        check("secret.txt.penc" in out, "encrypted file exists")
        out = b.cmd_output("cat secret.txt.penc")
        check("topsecretdata" not in out, "no plaintext in .penc")
        # Remove the original, then decrypt with a wrong
        # password first (must refuse, write nothing).
        b.cmd_output("rm secret.txt")
        open_app(b)
        time.sleep(0.5)
        b.key("d", 1.0)
        b.type_gui("wrongpass9")
        b.key("ret", 1.0)
        b.wait_for("filecrypt: decrypt refused", 60, "wrong password refused")
        b.key("esc", 1.0)
        out = b.cmd_output("ls")
        check("secret.txt.penc" in out and "secret.txt " not in out.replace("secret.txt.penc", ""),
              "nothing written on wrong password")
        # Right password restores the original.
        open_app(b)
        time.sleep(0.5)
        b.key("d", 1.0)
        b.type_gui("filepass1")
        b.key("ret", 1.0)
        b.wait_for("filecrypt: decrypted", 60, "decrypt")
        b.screendump("filecrypt-03.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("cat secret.txt")
        check("topsecretdata" in out, "original restored")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("filepass1" not in seg, "password never logged")
        out = b.cmd_output("echo FILECRYPT_ALIVE")
        check("FILECRYPT_ALIVE" in out, "shell alive at the end")
        print("FILECRYPT TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("FILECRYPT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("FILECRYPT TEST FAILED:", e)
        sys.exit(1)
