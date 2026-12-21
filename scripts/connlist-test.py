#!/usr/bin/env python3
"""Connection List test (batch 43, 60/110).

A real HTTP server on the host (reached at 10.0.2.2
through QEMU user networking) drip-feeds a large body
so a download stays ESTABLISHED while the Connection
List is opened: the list must show that exact
connection (peer 10.0.2.2:PORT, ESTABLISHED, received
bytes > 0) and the recent UDP peers from DHCP
(port 67). Disconnecting it from the list (admin)
must close it for real: the row leaves the current
list, appears in the closed history as CLOSED
(by user), the host server sees the peer close, and
the download manager then reports the item failed.
Opened from the launcher (Down x13, Right x5).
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
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-connlist.img")
sg.LOG = os.path.join(ROOT, "build", "boot-connlist.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-connlist.sock")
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

PORT = 18084
TOTAL = 64 * 1024
SEEN = {"get": 0, "peer_closed": False}
SEEN_LOCK = threading.Lock()

def handle(conn):
    try:
        conn.settimeout(30)
        f = conn.makefile("rb")
        line = f.readline().decode("utf-8", "replace")
        while True:
            h = f.readline().decode("utf-8", "replace")
            if not h or h in ("\r\n", "\n"):
                break
        if not line.startswith("GET "):
            return
        with SEEN_LOCK:
            SEEN["get"] += 1
        head = ("HTTP/1.1 200 OK\r\n"
                "Content-Length: %d\r\n"
                "Accept-Ranges: bytes\r\n"
                "Connection: close\r\n\r\n" % TOTAL)
        conn.sendall(head.encode())
        chunk = b"x" * 512
        sent = 0
        conn.settimeout(0.2)
        while sent < TOTAL:
            try:
                conn.sendall(chunk)
            except OSError:
                with SEEN_LOCK:
                    SEEN["peer_closed"] = True
                return
            sent += len(chunk)
            # Watch for the peer closing (FIN/RST)
            # between drips.
            deadline = time.time() + 1.5
            while time.time() < deadline:
                try:
                    data = conn.recv(1, socket.MSG_PEEK)
                except socket.timeout:
                    continue
                except OSError:
                    with SEEN_LOCK:
                        SEEN["peer_closed"] = True
                    return
                if data == b"":
                    with SEEN_LOCK:
                        SEEN["peer_closed"] = True
                    return
                break
    except OSError:
        pass
    finally:
        try:
            conn.close()
        except OSError:
            pass

def serve():
    srv = socket.socket(socket.AF_INET,
                        socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET,
                   socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(4)
    srv.settimeout(300)
    try:
        while True:
            conn, _ = srv.accept()
            threading.Thread(target=handle,
                             args=(conn,),
                             daemon=True).start()
    except OSError:
        pass
    finally:
        srv.close()

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-connlist")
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
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)
    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)

_KEYMAP = {
    " ": "spc", "-": "minus", ".": "dot", ",": "comma",
    ";": "semicolon", ":": "shift-semicolon",
    "/": "slash", "_": "shift-minus",
    "?": "shift-slash", "=": "equal",
    "&": "shift-7", "%": "shift-5",
}

def type_text(b, text, delay=0.14):
    for ch in text:
        if ch == "\n":
            b.key("ret", 0.5)
        elif ch in _KEYMAP:
            b.key(_KEYMAP[ch], delay)
        elif ch.isupper():
            b.key("shift-" + ch.lower(), delay)
        else:
            b.key(ch, delay)

def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")

def open_launcher(b):
    for _ in range(3):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")

def open_connlist(b):
    open_launcher(b)
    for _ in range(13):
        b.key("down", 0.5)
    for _ in range(5):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Connection List", 20,
               "launcher picks Connection List")
    b.wait_for("connlist: opened", 20, "enter hook")

def open_download(b):
    open_launcher(b)
    for _ in range(13):
        b.key("down", 0.5)
    for _ in range(4):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Download Manager", 20,
               "launcher picks Download Manager")
    b.wait_for("download: opened", 20, "enter hook")

def serial_text(b):
    return bytes(b.buf).decode("utf-8", "replace")

SAMPLE_RE = re.compile(
    r"connlist: sample tcp=(\d+) udp=(\d+) hist=(\d+)")

def wait_sample(b, pred, timeout, what):
    """Wait until a logged sample satisfies pred(counts).

    The guest logs a sample when the counts change (and
    on R), so this does not depend on key delivery
    timing, which can lag badly on a fresh boot.
    """
    deadline = time.time() + timeout
    while time.time() < deadline:
        found = SAMPLE_RE.findall(serial_text(b))
        for tcp, udp, hist in found:
            counts = {"tcp": int(tcp), "udp": int(udp),
                      "hist": int(hist)}
            if pred(counts):
                time.sleep(1.0)
                rows = re.findall(
                    r"connlist: row ([^\r\n]+)",
                    serial_text(b))
                return counts, rows
        time.sleep(0.5)
    raise Failure("no sample matching %s; samples=%r"
                  % (what,
                     SAMPLE_RE.findall(serial_text(b))))

def esc_to_terminal(b):
    for _ in range(8):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    raise Failure("Esc did not return to the terminal")

def main():
    os.chdir(ROOT)
    threading.Thread(target=serve, daemon=True).start()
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
        # No network use yet: no TCP connections.
        open_connlist(b)
        b.wait_for("connlist: isolated app started", 30,
                   "guest running")
        counts, rows = wait_sample(
            b, lambda c: True, 60, "initial sample")
        print("ok: initial sample %r" % counts)
        check(counts["tcp"] == 0,
              "no TCP connections before any network use")
        esc_to_terminal(b)
        # Start a slow download; it stays connected.
        open_download(b)
        b.wait_for("download: isolated app started", 30,
                   "download guest running")
        time.sleep(1.0)
        type_text(b, "http://10.0.2.2:%d/slow.bin\n" % PORT)
        time.sleep(0.8)
        b.key("ret", 1.0)
        b.wait_for("download: started host=10.0.2.2 "
                   "name=slow.bin range=0", 60,
                   "download started")
        b.wait_for("download: progress received=", 60,
                   "download progressing")
        with SEEN_LOCK:
            gets = SEEN["get"]
        check(gets >= 1,
              "host server saw the GET (%d)" % gets)
        esc_to_terminal(b)
        # The list must show the live connection.
        open_connlist(b)
        counts, rows = wait_sample(
            b, lambda c: c["tcp"] >= 1, 120,
            "live TCP connection")
        print("ok: sample during download %r" % counts)
        check(counts["tcp"] >= 1,
              "one live TCP connection listed")
        pat = re.compile(
            r"TCP 10\.0\.2\.2:%d\s+local (\d+)\s+"
            r"ESTABLISHED\s+rx ([0-9.]+) (B|KB|MB) "
            r"tx ([0-9.]+) (B|KB|MB)" % PORT)
        m = None
        for row in rows:
            mm = pat.search(row)
            if mm:
                m = mm
        check(m is not None,
              "download connection row present: %r"
              % (rows[-6:],))
        check(float(m.group(2)) > 0,
              "received payload bytes counted (%s %s)"
              % (m.group(2), m.group(3)))
        check(counts["udp"] >= 1 and
              any(":67" in r and r.startswith("UDP")
                  for r in rows),
              "recent UDP peer from DHCP listed: %r"
              % (rows[-6:],))
        # Disconnect it (selection starts on the TCP
        # row; D asks, Y confirms). Retry the pair in
        # case a key is lost; pressing D again while
        # the confirmation is up is harmless.
        for _ in range(24):
            if ("connlist: disconnected 10.0.2.2:%d"
                    % PORT) in serial_text(b):
                break
            b.key("d", 0.8)
            b.key("y", 1.0)
            time.sleep(5.0)
        b.wait_for("connlist: disconnected 10.0.2.2:%d"
                   % PORT, 30, "disconnect logged")
        print("ok: disconnect logged")
        counts, rows = wait_sample(
            b, lambda c: c["tcp"] == 0 and c["hist"] >= 1,
            120, "closed history after disconnect")
        print("ok: sample after disconnect %r" % counts)
        check(counts["tcp"] == 0,
              "connection gone from the current list")
        check(counts["hist"] >= 1 and
              any("10.0.2.2:%d" % PORT in r and
                  "CLOSED (by user)" in r for r in rows),
              "closed history shows the disconnect: %r"
              % (rows[-6:],))
        # The host must see the peer close for real.
        deadline = time.time() + 30
        closed = False
        while time.time() < deadline:
            with SEEN_LOCK:
                closed = SEEN["peer_closed"]
            if closed:
                break
            time.sleep(0.5)
        check(closed, "host server saw the peer close")
        # The owning app reports the failure.
        esc_to_terminal(b)
        open_download(b)
        b.wait_for("download: failed name=slow.bin", 90,
                   "download reports the forced close")
        print("ok: download failed after disconnect")
        esc_to_terminal(b)
        out = b.cmd_output("echo CONNLIST_DONE")
        check("CONNLIST_DONE" in out,
              "shell alive at the end")
        print("CONNLIST TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("CONNLIST TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("CONNLIST TEST FAILED:", e)
        sys.exit(1)
