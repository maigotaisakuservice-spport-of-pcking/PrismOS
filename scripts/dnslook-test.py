#!/usr/bin/env python3
"""DNS Lookup test (batch 42, 55/110).

A host-side DNS server (TCP transport) (10.0.2.2:15353 through QEMU
user networking) answers the guest query for example.com
with an A record and an MX record (compression pointers
included). The guest must parse and report both, and the
saved file must contain them. Opened from the launcher
(Down x13, Right x0).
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-dnslook.img")
sg.LOG = os.path.join(ROOT, "build", "boot-dnslook.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-dnslook.sock")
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

DNS_PORT = 15353
SEEN = {"queries": 0}

def build_reply(query):
    qid = query[:2]
    # question section: labels + type + class
    pos = 12
    while query[pos] != 0:
        pos += query[pos] + 1
    question = query[12:pos + 5]
    header = qid + struct.pack(">HHHHH", 0x8180, 1, 2, 0, 0)
    ans1 = (b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 300, 4)
            + bytes([93, 184, 216, 34]))
    mx_rdata = struct.pack(">H", 10) + b"\x04mail\xc0\x0c"
    ans2 = (b"\xc0\x0c"
            + struct.pack(">HHIH", 15, 1, 60, len(mx_rdata))
            + mx_rdata)
    return header + question + ans1 + ans2

def server_thread():
    # DNS over TCP (length-prefixed). Host UDP sends are
    # blocked in this sandbox, so the app UDP attempts time
    # out and its TCP fallback is what gets exercised here;
    # the UDP path is the same code the resolver uses.
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", DNS_PORT))
    srv.listen(4)
    srv.settimeout(600)
    try:
        while True:
            conn, _addr = srv.accept()
            with conn:
                head = b""
                while len(head) < 2:
                    chunk = conn.recv(2 - len(head))
                    if not chunk:
                        break
                    head += chunk
                if len(head) < 2:
                    continue
                want = (head[0] << 8) | head[1]
                data = b""
                while len(data) < want:
                    chunk = conn.recv(want - len(data))
                    if not chunk:
                        break
                    data += chunk
                SEEN["queries"] += 1
                reply = build_reply(data)
                conn.sendall(bytes([len(reply) >> 8,
                                    len(reply) & 0xFF]) + reply)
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
    shot = os.path.join(ROOT, "build", "shots-dnslook")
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
    b.key("ret", 1.0)
    b.wait_for("launcher: DNS Lookup", 20,
               "launcher picks DNS Lookup")
    b.wait_for("dnslook: opened", 20, "enter hook")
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
        b.wait_for("dnslook: isolated app started", 30,
                   "guest running")
        time.sleep(1.0)
        type_text(b, "example.com")
        b.key("tab", 0.5)
        b.key("backspace", 0.3)  # clear default "A"
        type_text(b, "A 10.0.2.2:15353")
        b.key("ret", 1.0)
        b.wait_for("dnslook: answers=2 rcode=0", 60,
                   "dns answer")
        b.wait_for("mail.example.com", 20, "answer text")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("example.com A ttl=300 93.184.216.34" in seg,
              "A record parsed")
        check("example.com MX ttl=60 10 mail.example.com"
              in seg, "MX record parsed")
        check(SEEN["queries"] >= 1, "server saw the query")
        for _ in range(3):
            b.key("f6", 1.0)
            try:
                b.wait_for("dnslook: saved", 8, "save")
                break
            except sg.SettingsGuiTestFailure:
                continue
        else:
            raise Failure("save did not happen")
        b.key("esc", 1.0)
        out = b.cmd_output("cat dnslook.txt")
        check("93.184.216.34" in out,
              "saved file has the answer: %r" % out[:160])
        out = b.cmd_output("echo DNSLOOK_DONE")
        check("DNSLOOK_DONE" in out, "shell alive at the end")
        print("DNSLOOK TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DNSLOOK TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("DNSLOOK TEST FAILED:", e)
        sys.exit(1)
