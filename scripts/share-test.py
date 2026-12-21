#!/usr/bin/env python3
"""Shared Folder test (batch 42, 57/110).

The guest shares about.txt over HTTP on port 18089 with
a token (QEMU hostfwd). The host must get 403 without
the token and the real file body with it. Opened from
the launcher (Down x13, Right x2).
"""
import importlib.util
import os
import socket
import struct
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-share.img")
sg.LOG = os.path.join(ROOT, "build", "boot-share.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-share.sock")
_orig_popen = sg.subprocess.Popen
def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        args = list(args) + [
            "-netdev",
            "user,id=net0,hostfwd=tcp::18089-:18089",
            "-device", "e1000,netdev=net0"]
    return _orig_popen(args, **kw)
sg.subprocess.Popen = _popen
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)


SHARE_PORT = 18089

def http_get(path):
    conn = socket.create_connection(("127.0.0.1", SHARE_PORT),
                                    timeout=30)
    try:
        conn.sendall(("GET %s HTTP/1.0\r\n"
                      "Host: 127.0.0.1\r\n\r\n"
                      % path).encode())
        data = b""
        while True:
            chunk = conn.recv(4096)
            if not chunk:
                break
            data += chunk
        return data.decode("utf-8", "replace")
    finally:
        conn.close()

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
    shot = os.path.join(ROOT, "build", "shots-share")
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
    for _ in range(13):
        b.key("down", 0.6)
    for _ in range(2):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Shared Folder", 20,
               "launcher picks Shared Folder")
    b.wait_for("share: opened", 20, "enter hook")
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
        b.wait_for("share: isolated app started", 30,
                   "guest running")
        time.sleep(1.0)
        type_text(b, "about.txt")
        b.key("tab", 0.5)
        for _ in range(5):
            b.key("backspace", 0.3)
        type_text(b, "18089 token123")
        b.key("ret", 1.0)
        b.wait_for("share: listening port=18089", 60,
                   "share listening")
        denied = http_get("/about.txt")
        check("403" in denied.split("\r\n")[0],
              "no token is refused: %r"
              % denied.split("\r\n")[0])
        served = http_get("/about.txt?k=token123")
        check("200" in served.split("\r\n")[0],
              "token request served: %r"
              % served.split("\r\n")[0])
        check("PrismOS is built to be customized" in served,
              "real file body received")
        b.wait_for("share: stopped served=1 denied=1", 90,
                   "share auto-stopped after requests")
        b.key("esc", 1.0)
        out = b.cmd_output("echo SHARE_DONE")
        check("SHARE_DONE" in out, "shell alive at the end")
        print("SHARE TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("SHARE TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SHARE TEST FAILED:", e)
        sys.exit(1)
