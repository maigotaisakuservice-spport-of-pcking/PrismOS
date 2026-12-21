#!/usr/bin/env python3
"""Traffic Monitor test (batch 43, 58/110).

A real HTTP server on the host (reached at 10.0.2.2
through QEMU user networking) serves a 12KB body.
The monitor is opened first and its received-byte
counter sampled, then the shell fetches the body for
real, then the monitor is reopened: the received
bytes, received packets and the TCP breakdown must
all have grown by the fetch. Clearing must zero the
displayed totals. Opened from the launcher
(Down x13, Right x3).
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-traffic.img")
sg.LOG = os.path.join(ROOT, "build", "boot-traffic.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-traffic.sock")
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

PORT = 18081
BODY = b"T" * (12 * 1024)
SEEN = {"get": 0}
SEEN_LOCK = threading.Lock()

def serve():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(4)
    srv.settimeout(300)
    try:
        while True:
            conn, _ = srv.accept()
            try:
                conn.settimeout(60)
                f = conn.makefile("rb")
                line = f.readline().decode("utf-8", "replace")
                while True:
                    h = f.readline().decode("utf-8", "replace")
                    if not h or h in ("\r\n", "\n"):
                        break
                if line.startswith("GET "):
                    with SEEN_LOCK:
                        SEEN["get"] += 1
                    head = ("HTTP/1.0 200 OK\r\n"
                            "Content-Length: %d\r\n"
                            "Connection: close\r\n\r\n"
                            % len(BODY))
                    conn.sendall(head.encode() + BODY)
            except OSError:
                pass
            finally:
                conn.close()
    except OSError:
        pass
    finally:
        srv.close()

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-traffic")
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
    for _ in range(3):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Traffic Monitor", 20,
               "launcher picks Traffic Monitor")
    b.wait_for("traffic: opened", 20, "enter hook")
SAMPLE_RE = re.compile(
    r"traffic: sample rx=(\d+) tx=(\d+) rxpkts=(\d+) "
    r"txpkts=(\d+) tcp_rx=(\d+)")
def last_sample(b):
    text = bytes(b.buf).decode("utf-8", "replace")
    found = SAMPLE_RE.findall(text)
    if not found:
        raise Failure("no traffic sample in serial log")
    rx, tx, rxpkts, txpkts, tcp_rx = found[-1]
    return {"rx": int(rx), "tx": int(tx),
            "rxpkts": int(rxpkts), "txpkts": int(txpkts),
            "tcp_rx": int(tcp_rx)}
def sample_now(b):
    b.key("r", 1.0)
    b.wait_for("traffic: sample rx=", 20, "sample logged")
    time.sleep(0.5)
    return last_sample(b)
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
        open_app(b)
        b.wait_for("traffic: isolated app started", 30,
                   "guest running")
        time.sleep(1.0)
        before = sample_now(b)
        print("ok: sample before fetch: %r" % before)
        b.key("esc", 1.0)
        out = b.cmd_output("fetch 10.0.2.2:%d /big" % PORT,
                           timeout=90)
        check("TTTT" in out,
              "real fetch received the body: %r" % out[:80])
        with SEEN_LOCK:
            gets = SEEN["get"]
        check(gets >= 1, "host server saw the GET (%d)" % gets)
        open_app(b)
        time.sleep(1.0)
        after = sample_now(b)
        print("ok: sample after fetch: %r" % after)
        check(after["rx"] - before["rx"] >= 8000,
              "received bytes grew by the fetch (%d -> %d)"
              % (before["rx"], after["rx"]))
        check(after["tcp_rx"] - before["tcp_rx"] >= 8000,
              "TCP received bytes grew (%d -> %d)"
              % (before["tcp_rx"], after["tcp_rx"]))
        check(after["rxpkts"] > before["rxpkts"],
              "received packets grew (%d -> %d)"
              % (before["rxpkts"], after["rxpkts"]))
        check(after["tx"] > before["tx"],
              "sent bytes grew (%d -> %d)"
              % (before["tx"], after["tx"]))
        # Clear zeroes the displayed totals.
        b.key("c", 1.0)
        b.wait_for("traffic: sample rx=", 20, "clear logged")
        time.sleep(0.5)
        cleared = last_sample(b)
        check(cleared["rx"] == 0 and cleared["tx"] == 0,
              "clear zeroes displayed totals: %r" % cleared)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TRAFFIC_DONE")
        check("TRAFFIC_DONE" in out, "shell alive at the end")
        print("TRAFFIC TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("TRAFFIC TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("TRAFFIC TEST FAILED:", e)
        sys.exit(1)
