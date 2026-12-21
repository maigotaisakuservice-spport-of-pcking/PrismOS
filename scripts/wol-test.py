#!/usr/bin/env python3
"""Wake-on-LAN test (batch 42, 56/110).

A host-side UDP listener (10.0.2.2:19009 through QEMU
user networking) must receive the exact 102-byte magic
packet for the registered MAC; where host UDP delivery is
blocked (this sandbox), the QEMU frame dump must contain
the exact packet instead. Whether a real machine
wakes depends on that machine. Opened from the launcher
(Down x13, Right x1).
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-wol.img")
sg.LOG = os.path.join(ROOT, "build", "boot-wol.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-wol.sock")
_orig_popen = sg.subprocess.Popen
def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        pcap = os.path.join(ROOT, "build", "wol-dump.pcap")
        args = list(args) + ["-netdev", "user,id=net0",
                             "-device", "e1000,netdev=net0",
                             "-object",
                             "filter-dump,id=dump0,"
                             "netdev=net0,file=" + pcap]
    return _orig_popen(args, **kw)
sg.subprocess.Popen = _popen
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)


UDP_PORT = 19009
RECEIVED = []

def server_thread():
    srv = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", UDP_PORT))
    srv.settimeout(600)
    try:
        while True:
            data, _ = srv.recvfrom(2048)
            RECEIVED.append(data)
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
    shot = os.path.join(ROOT, "build", "shots-wol")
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
    b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Wake-on-LAN", 20,
               "launcher picks Wake-on-LAN")
    b.wait_for("wol: opened", 20, "enter hook")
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
        b.wait_for("wol: isolated app started", 30,
                   "guest running")
        time.sleep(1.0)
        type_text(b, "desktop1")
        b.key("tab", 0.5)
        type_text(b, "aa:bb:cc:dd:ee:ff 10.0.2.2:19009")
        for _ in range(3):
            b.key("f6", 1.0)
            try:
                b.wait_for("wol: added", 8, "register")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("register did not happen")
        b.key("ret", 1.0)
        b.wait_for("wol: sent aa:bb:cc:dd:ee:ff", 60,
                   "magic packet sent")
        mac = bytes([0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF])
        magic = b"\xff" * 6 + mac * 16
        for _ in range(50):
            if RECEIVED:
                break
            time.sleep(0.2)
        if RECEIVED:
            check(RECEIVED[0] == magic,
                  "host received the exact 102-byte "
                  "magic packet")
        else:
            # Host UDP sends are blocked in this sandbox, so
            # QEMU cannot deliver the datagram to the host
            # listener. The frame dump proves the exact
            # packet left the guest NIC instead.
            time.sleep(2)
            pcap = os.path.join(ROOT, "build",
                                "wol-dump.pcap")
            with open(pcap, "rb") as fh:
                dump = fh.read()
            check(magic in dump,
                  "exact 102-byte magic packet in the "
                  "guest frame dump (%d bytes captured)"
                  % len(dump))
        b.key("esc", 1.0)
        out = b.cmd_output("echo WOL_DONE")
        check("WOL_DONE" in out, "shell alive at the end")
        print("WOL TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("WOL TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("WOL TEST FAILED:", e)
        sys.exit(1)
