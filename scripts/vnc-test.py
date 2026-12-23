#!/usr/bin/env python3
"""Remote Desktop test (110-app program batch 41, 51/110).

A real RFB (VNC) server on the host (reached at
10.0.2.2 through QEMU user networking) requires VNC
authentication with the password "secret": the test
checks the DES challenge response byte for byte
(challenge 00..0f, expected response computed from
the RFB specification), then serves a 320x240 desktop
named TestDesk. The frame starts red; after the guest
sends the key 'x' it turns green, and after a pointer
click it turns blue. Screenshots prove the remote
frame is really drawn, and the server proves the key
and pointer events arrived. Ctrl+Q disconnects.
The password must never reach the serial log.
Opened from the launcher (Down x12, Right x2).
"""
import importlib.util
import os
import socket
import struct
import sys
import threading
import time
# CI runners are slower: PRISM_TEST_DELAY_SCALE stretches
# this script's own waits/delays there (the borrowed Boot
# already scales its wait_for/key/send). Assertions are
# unchanged; a real failure still fails.
SCALE = float(os.environ.get("PRISM_TEST_DELAY_SCALE", "1"))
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-vnc.img")
sg.LOG = os.path.join(ROOT, "build", "boot-vnc.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-vnc.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-vnc")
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

PORT = 15900
EXPECTED_RESPONSE = bytes.fromhex(
    "ee22539f33a5983ec12f9c2edbc995dd")
SEEN = {"auth_ok": False, "keys": [], "pointers": [],
        "pixel_format": None, "encodings": None}
SEEN_LOCK = threading.Lock()
COLORS = {"red": (0x20, 0x20, 0xC0),   # B,G,R on the wire
          "green": (0x20, 0xC0, 0x20),
          "blue": (0xC0, 0x20, 0x20)}
state = {"color": "red", "dirty": True}

def recv_exact(conn, n):
    data = b""
    while len(data) < n:
        chunk = conn.recv(n - len(data))
        if not chunk:
            raise ConnectionError("closed")
        data += chunk
    return data

def send_frame(conn):
    b, g, r = COLORS[state["color"]]
    px = bytes([b, g, r, 0]) * (320 * 240)
    head = struct.pack(">BBH", 0, 0, 1)
    rect = struct.pack(">HHHHI", 0, 0, 320, 240, 0)
    conn.sendall(head + rect + px)

def serve_one(conn):
    conn.settimeout(120 * SCALE)
    conn.sendall(b"RFB 003.008\n")
    version = recv_exact(conn, 12)
    assert version == b"RFB 003.008\n", version
    conn.sendall(bytes([1, 2]))  # one type: VNC auth
    chosen = recv_exact(conn, 1)[0]
    assert chosen == 2, chosen
    conn.sendall(bytes(range(16)))  # challenge
    response = recv_exact(conn, 16)
    with SEEN_LOCK:
        SEEN["auth_ok"] = response == EXPECTED_RESPONSE
    conn.sendall(struct.pack(">I", 0))  # security result OK
    client_init = recv_exact(conn, 1)
    assert client_init == b"\x01", client_init
    name = b"TestDesk"
    server_init = struct.pack(">HH", 320, 240)
    server_init += bytes([32, 24, 0, 1]) \
        + struct.pack(">HHH", 255, 255, 255) \
        + bytes([16, 8, 0]) + b"\x00\x00\x00"
    server_init += struct.pack(">I", len(name)) + name
    conn.sendall(server_init)
    while True:
        mtype = conn.recv(1)
        if not mtype:
            return
        t = mtype[0]
        if t == 0:  # SetPixelFormat
            rest = recv_exact(conn, 19)
            with SEEN_LOCK:
                SEEN["pixel_format"] = rest[3:7]
        elif t == 2:  # SetEncodings
            rest = recv_exact(conn, 3)
            count = struct.unpack(">H", rest[1:3])[0]
            enc = recv_exact(conn, 4 * count)
            with SEEN_LOCK:
                SEEN["encodings"] = [
                    struct.unpack(">i", enc[i*4:i*4+4])[0]
                    for i in range(count)]
        elif t == 3:  # FramebufferUpdateRequest
            recv_exact(conn, 9)
            # Like a real server: only reply when the
            # frame actually changed.
            if state["dirty"]:
                state["dirty"] = False
                send_frame(conn)
        elif t == 4:  # KeyEvent
            rest = recv_exact(conn, 7)
            down = rest[0]
            keysym = struct.unpack(">I", rest[3:7])[0]
            with SEEN_LOCK:
                SEEN["keys"].append((down, keysym))
            if down and keysym == ord("x"):
                state["color"] = "green"
                state["dirty"] = True
        elif t == 5:  # PointerEvent
            rest = recv_exact(conn, 5)
            mask = rest[0]
            x, y = struct.unpack(">HH", rest[1:5])
            with SEEN_LOCK:
                SEEN["pointers"].append((mask, x, y))
            if mask & 1:
                state["color"] = "blue"
                state["dirty"] = True
        else:
            raise ConnectionError("bad client message %d" % t)

def server_thread():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(2)
    srv.settimeout(600 * SCALE)
    try:
        while True:
            conn, _ = srv.accept()
            try:
                serve_one(conn)
            except Exception as exc:
                print("vnc server: %r" % (exc,))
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
    os.makedirs(SHOT_DIR, exist_ok=True)
    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        if os.path.exists(path):
            os.unlink(path)
        b.hmp("screendump %s" % path)
        # QEMU writes the PPM asynchronously; on a slow
        # runner a fixed sleep reads a stale or
        # half-written file, so the cursor position (and
        # the frame colour) lags the real screen. Poll
        # until the pixel data is whole.
        deadline = time.time() + 15 * SCALE
        while time.time() < deadline:
            try:
                w, h, raw = ai.read_ppm(path)
                if len(raw) >= w * h * 3:
                    return w, h, raw
            except (OSError, ai.Failure):
                pass
            time.sleep(0.2)
        raise Failure("screendump never completed")
    def mouse_click():
        # Hold the button long enough for the guest's
        # polled edge detection to see it under load.
        b.hmp("mouse_button 1"); time.sleep(1.2 * SCALE)
        b.hmp("mouse_button 0"); time.sleep(0.5 * SCALE)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5 * SCALE)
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
    # The desktop (and its taskbar) comes up after the
    # welcome line; clicking before that loses the click.
    b.wait_for("desktop: ready", 60, "desktop ready")
    time.sleep(1.0 * SCALE)
def open_app(b):
    for _ in range(5):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8, "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")
    for _ in range(12):
        b.key("down", 0.6)
    b.key("right", 0.7)
    b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Remote Desktop", 20, "launcher picks Remote Desktop")
    b.wait_for("vnc: opened", 20, "enter hook")
def color_px(b, name, rgb):
    w, h, raw = b.screendump(name)
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
            if (abs(raw[i] - rgb[0]) < 24 and
                    abs(raw[i+1] - rgb[1]) < 24 and
                    abs(raw[i+2] - rgb[2]) < 24):
                n += 1
    return n
def wait_color(b, name, rgb, what):
    # The remote frame is drawn asynchronously after the
    # serial log line; poll the screen until the colour
    # really covers the frame (same threshold as before)
    # instead of trusting one dump after a fixed sleep.
    deadline = time.time() + 30 * SCALE
    n = 0
    while True:
        n = color_px(b, name, rgb)
        if n > 20000 or time.time() >= deadline:
            break
        time.sleep(0.5 * SCALE)
    check(n > 20000, "%s (%d px)" % (what, n))
def wait_seen(pred, what):
    # The server thread records events asynchronously;
    # wait until it has seen them (the check itself is
    # unchanged and still fails if they never arrive).
    deadline = time.time() + 20 * SCALE
    while time.time() < deadline:
        with SEEN_LOCK:
            if pred():
                break
        time.sleep(0.2)
    with SEEN_LOCK:
        check(pred(), what)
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
        b.wait_for("vnc: isolated app started", 30, "guest running")
        time.sleep(1.0 * SCALE)
        type_text(b, "10.0.2.2:15900")
        b.key("tab", 0.8)
        type_text(b, "secret")
        b.key("ret", 1.0)
        b.wait_for("vnc: guest connected 320x240", 60, "connected")
        wait_seen(lambda: SEEN["auth_ok"],
                  "DES auth response correct")
        wait_seen(
            lambda: SEEN["pixel_format"] == bytes([32, 24, 0, 1]),
            "32bpp pixel format requested")
        wait_seen(lambda: SEEN["encodings"] == [0, 1],
                  "Raw + CopyRect encodings")
        b.wait_for("vnc: frame updated", 30, "first frame")
        wait_color(b, "vnc-01.ppm", (0xC0, 0x20, 0x20),
                   "red remote frame drawn")
        # Key to the remote: frame turns green.
        b.key("x", 1.0)
        b.wait_for("vnc: key sent", 20, "key forwarded")
        wait_seen(lambda: (1, ord("x")) in SEEN["keys"] and
                  (0, ord("x")) in SEEN["keys"],
                  "server saw key x down/up: %r" % (SEEN["keys"],))
        wait_color(b, "vnc-02.ppm", (0x20, 0xC0, 0x20),
                   "green frame after key")
        # Pointer click in the frame: turns blue.
        b.mouse_to(640, 400)
        b.mouse_click()
        b.wait_for("vnc: pointer sent", 20, "pointer forwarded")
        wait_seen(
            lambda: any(p[0] & 1 for p in SEEN["pointers"]),
            "server saw pointer click: %r" % (SEEN["pointers"],))
        with SEEN_LOCK:
            clicks = [p for p in SEEN["pointers"] if p[0] & 1]
            check(0 <= clicks[0][1] < 320 and
                  0 <= clicks[0][2] < 240,
                  "pointer inside remote: %r" % (clicks[0],))
        wait_color(b, "vnc-03.ppm", (0x20, 0x20, 0xC0),
                   "blue frame after click")
        # Disconnect with Ctrl+Q.
        b.key("ctrl-q", 1.0)
        b.wait_for("vnc: guest disconnected", 20, "disconnected")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("secret" not in seg, "password never logged")
        b.key("esc", 1.0)
        out = b.cmd_output("echo VNC_DONE")
        check("VNC_DONE" in out, "shell alive at the end")
        print("VNC TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("VNC TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("VNC TEST FAILED:", e)
        sys.exit(1)
