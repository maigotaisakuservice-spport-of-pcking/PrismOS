#!/usr/bin/env python3
"""Network Speed Test test (batch 41, 53/110).

A real HTTP server on the host (reached at 10.0.2.2
through QEMU user networking) serves a 512KB body
for GET and reads the 256KB POST body. The test
checks the measured download byte count covers the
served body, the upload byte count is exactly the
256KB the server received, and both elapsed times
are real (positive). Opened from the launcher
(Down x12, Right x4).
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
    spec = importlib.util.spec_from_file_location(name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod
ai = _load("appisolation_test", "appisolation-test.py")
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build", "test-disk-speed.img")
sg.LOG = os.path.join(ROOT, "build", "boot-speed.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-speed.sock")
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

PORT = 18080
BODY = b"S" * (512 * 1024)
SEEN = {"get": 0, "post_bytes": 0}
SEEN_LOCK = threading.Lock()

def serve_one(conn):
    conn.settimeout(120)
    f = conn.makefile("rb")
    line = f.readline().decode("utf-8", "replace").strip()
    headers = {}
    while True:
        h = f.readline().decode("utf-8", "replace").strip()
        if not h:
            break
        if ":" in h:
            k, v = h.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    if line.startswith("GET "):
        with SEEN_LOCK:
            SEEN["get"] += 1
        head = ("HTTP/1.0 200 OK\r\nContent-Length: %d\r\n"
                "Connection: close\r\n\r\n" % len(BODY))
        conn.sendall(head.encode() + BODY)
    elif line.startswith("POST "):
        want = int(headers.get("content-length", "0"))
        got = 0
        while got < want:
            chunk = f.read(min(65536, want - got))
            if not chunk:
                break
            got += len(chunk)
        with SEEN_LOCK:
            SEEN["post_bytes"] += got
        conn.sendall(b"HTTP/1.0 200 OK\r\n"
                     b"Content-Length: 2\r\n"
                     b"Connection: close\r\n\r\nok")
    else:
        conn.sendall(b"HTTP/1.0 400 Bad\r\n"
                     b"Content-Length: 0\r\n\r\n")

def server_thread():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(4)
    srv.settimeout(600)
    try:
        while True:
            conn, _ = srv.accept()
            try:
                serve_one(conn)
            except Exception as exc:
                print("speed server: %r" % (exc,))
            finally:
                conn.close()
    except Exception:
        pass

_KEYMAP = {" ": "spc", "-": "minus", ".": "dot", ",": "comma",
           "/": "slash", "_": "shift-minus", ":": "shift-semicolon"}
def type_text(b, text, delay=0.14):
    for ch in text:
        if ch in _KEYMAP:
            b.key(_KEYMAP[ch], delay)
        elif ch.isupper():
            b.key("shift-" + ch.lower(), delay)
        else:
            b.key(ch, delay)
def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-speed")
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
    for _ in range(12):
        b.key("down", 0.6)
    for _ in range(4):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Network Speed Test", 20,
               "launcher picks Network Speed Test")
    b.wait_for("speed: opened", 20, "enter hook")
def main():
    os.chdir(ROOT)
    threading.Thread(target=server_thread, daemon=True).start()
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
        b.wait_for("speed: isolated app started", 30,
                   "guest running")
        time.sleep(1.0)
        type_text(b, "10.0.2.2:18080")
        b.key("ret", 1.0)
        b.wait_for("speed: guest down=", 120, "measured")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        m = re.search(r"speed: ping_ms=(-?\d+) "
                      r"connect_ms=(-?\d+) "
                      r"down_bytes=(\d+) down_ms=(\d+) "
                      r"up_bytes=(\d+) up_ms=(\d+)", seg)
        check(m is not None, "shell measurement line present")
        ping, connect, down_b, down_ms, up_b, up_ms = (
            int(m.group(i)) for i in range(1, 7))
        print("measured: ping=%dms connect=%dms "
              "down=%dB/%dms up=%dB/%dms"
              % (ping, connect, down_b, down_ms, up_b, up_ms))
        check(down_b >= len(BODY),
              "download bytes cover served body (%d)" % down_b)
        check(down_ms > 0, "download time measured (%d ms)"
              % down_ms)
        check(up_b == 262144,
              "upload bytes exact (%d)" % up_b)
        check(up_ms > 0, "upload time measured (%d ms)" % up_ms)
        with SEEN_LOCK:
            check(SEEN["get"] >= 1, "server saw GET")
            check(SEEN["post_bytes"] == 262144,
                  "server received POST bytes (%d)"
                  % SEEN["post_bytes"])
        b.key("esc", 1.0)
        out = b.cmd_output("echo SPEED_DONE")
        check("SPEED_DONE" in out, "shell alive at the end")
        print("SPEED TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("SPEED TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("SPEED TEST FAILED:", e)
        sys.exit(1)
