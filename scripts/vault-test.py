#!/usr/bin/env python3
"""Password Manager test (110-app program batch 38).
Opened from the launcher (Down x10, Right x4)."""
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-vault.img")
sg.LOG = os.path.join(ROOT, "build", "boot-vault.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-vault.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-vault")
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
    for _ in range(10):
        b.key("down", 0.6)
    for _ in range(4):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Password Manager", 20, "launcher picks Password Manager")
    b.wait_for("vault: opened", 20, "enter hook")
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
        open_app(b)
        b.wait_for("guisess: session started for app-vault.elf", 30, "session started")
        b.wait_for("vault: isolated app started", 30, "guest running")
        time.sleep(1.0)
        check(bright_px(b, "vault-01.ppm") > 200, "Password Manager renders")
        # Create the vault (master input is shell-side).
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("vault: created", 60, "vault created")
        # Add an entry: service/id/password/memo, Enter advances.
        b.key("n", 1.0)
        b.type_gui("mail")
        b.key("ret", 0.6)
        b.type_gui("user1")
        b.key("ret", 0.6)
        b.type_gui("entrypass9")
        b.key("ret", 0.6)
        b.type_gui("memo1")
        b.key("ret", 1.0)
        b.wait_for("vault: entry saved", 60, "entry saved")
        b.screendump("vault-02.ppm")
        # Reveal (shell overlay) and copy (no history).
        b.key("r", 1.0)
        b.wait_for("vault: revealed", 20, "reveal")
        b.key("c", 1.0)
        b.wait_for("vault: copied (no history)", 20, "copy")
        # Lock, wrong master must be refused, right one opens.
        b.key("l", 1.0)
        b.wait_for("vault: locked (manual)", 20, "manual lock")
        b.type_gui("wrongpass9")
        b.key("ret", 1.0)
        b.wait_for("vault: unlock refused", 60, "wrong master refused")
        b.type_gui("masterpass1")
        b.key("ret", 1.0)
        b.wait_for("vault: unlocked", 60, "unlock with right master")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("entrypass9" not in seg, "entry password never logged")
        check("masterpass1" not in seg, "master password never logged")
        b.screendump("vault-03.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo VAULT_ALIVE")
        check("VAULT_ALIVE" in out, "shell alive at the end")
        print("VAULT TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("VAULT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("VAULT TEST FAILED:", e)
        sys.exit(1)
