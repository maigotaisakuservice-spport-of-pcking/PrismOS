#!/usr/bin/env python3
"""Port Scanner test (batch 42, 54/110).

A real TCP listener on the host (10.0.2.2 through QEMU
user networking) listens on 18101. The guest scans
18100-18102 and must report exactly one open port
(18101); the closed neighbours must not be reported.
Opened from the launcher (Down x12, Right x5).
"""
import importlib.util
import os
import re
import socket
import sys
import threading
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-portscan.img")
sg.LOG = os.path.join(ROOT, "build", "boot-portscan.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-portscan.sock")
_orig_popen = sg.subprocess.Popen
def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        args = list(args) + ["-netdev", "user,id=net0",
                             "-device", "e1000,netdev=net0"]
    return _orig_popen(args, **kw)
sg.subprocess.Popen = _popen
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

OPEN_PORT = 18101
ACCEPTED = {"n": 0}

def server_thread():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", OPEN_PORT))
    srv.listen(4)
    srv.settimeout(600)
    try:
        while True:
            conn, _ = srv.accept()
            ACCEPTED["n"] += 1
            conn.close()
    except Exception:
        pass

_KEYMAP = {" ": "spc", "-": "minus", ".": "dot",
           ",": "comma", "/": "slash", "_": "shift-minus",
           ":": "shift-semicolon"}
def type_text(b, text, delay=0.14):
    for ch in text:
        if ch in _KEYMAP:
            b.key(_KEYMAP[ch], delay)
        elif ch.isupper():
            b.key("shift-" + ch.lower(), delay)
        else:
            b.key(ch, delay)
def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-portscan")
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
        b.hmp("mouse_move %d %d" % (dx, dy)); time.sleep(0.5)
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
def open_app(b):
    for _ in range(3):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")
    for _ in range(12):
        b.key("down", 0.6)
    for _ in range(5):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Port Scanner", 20,
               "launcher picks Port Scanner")
    b.wait_for("portscan: opened", 20, "enter hook")
def main():
    os.chdir(ROOT)
    threading.Thread(target=server_thread,
                     daemon=True).start()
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
        b.wait_for("portscan: isolated app started", 30,
                   "guest running")
        time.sleep(1.0)
        type_text(b, "10.0.2.2")
        b.key("tab", 0.5)
        # clear default range "1-64"
        for _ in range(4):
            b.key("backspace", 0.3)
        type_text(b, "18100-18102")
        b.key("ret", 1.0)
        b.wait_for("portscan: scanned=3 open=1", 120,
                   "scan result")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("portscan: open 18101" in seg,
              "open port reported")
        check("portscan: open 18100" not in seg and
              "portscan: open 18102" not in seg,
              "closed ports not reported")
        check(ACCEPTED["n"] >= 1,
              "host listener accepted a connection")
        for _ in range(3):
            b.key("f6", 1.0)
            try:
                b.wait_for("portscan: saved", 8, "save")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("save did not happen")
        b.key("esc", 1.0)
        out = b.cmd_output("cat portscan.txt")
        check("18101 open" in out,
              "saved file lists the open port: %r" % out[:160])
        out = b.cmd_output("echo PORTSCAN_DONE")
        check("PORTSCAN_DONE" in out, "shell alive at the end")
        print("PORTSCAN TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PORTSCAN TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("PORTSCAN TEST FAILED:", e)
        sys.exit(1)
