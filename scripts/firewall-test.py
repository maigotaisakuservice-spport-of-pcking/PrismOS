#!/usr/bin/env python3
"""Firewall Manager test (110-app program batch 39).

Real traffic proof in QEMU user networking, not just UI:
  * host HTTP server on 18102, guest fetches it through
    10.0.2.2 (outbound), and hostfwd 18101 -> guest
    serve 8080 (inbound);
  * no rules: both directions work;
  * a deny-out rule added in the GUI (admin) actually
    stops the guest fetch (host sees no new request)
    and its hit count grows;
  * disabling the rule in the GUI lets traffic through
    again, re-enabling blocks, deleting restores;
  * a deny-in rule for the service port stops the
    host connection to the guest server;
  * default-deny inbound still lets replies to allowed
    outbound fetches through (established), while
    default-deny outbound stops fetches;
  * rules persist across a reboot (fw.txt);
  * a legacy fw.txt (one IPv4 per line) still loads as
    a both-directions drop rule.
"""
import importlib.util
import os
import re
import socket
import sys
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, HTTPServer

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
sg.DISK = os.path.join(ROOT, "build", "test-disk-firewall.img")
sg.LOG = os.path.join(ROOT, "build", "boot-firewall.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-firewall.sock")
sg.DEBUG_LOG = os.path.join(ROOT, "build",
                            "qemu-debug-firewall.log")
HOST_HTTP = 18102
HOST_FWD = 18101


class Failure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)


class Boot(sg.Boot):
    """settings Boot plus user networking with hostfwd."""

    def __init__(self):
        import pty
        import subprocess
        import termios
        import tty
        self.buf = bytearray()
        self.pos = 0
        self.log_file = open(sg.LOG, "wb")
        master_fd, slave_fd = pty.openpty()
        tty.setraw(slave_fd)
        attrs = termios.tcgetattr(slave_fd)
        attrs[3] &= ~(termios.ECHO | termios.ICANON)
        termios.tcsetattr(slave_fd, termios.TCSANOW, attrs)
        self.master_fd = master_fd
        if os.path.exists(sg.MON):
            os.unlink(sg.MON)
        args = [sg.QEMU, "-cdrom", sg.ISO,
                "-drive",
                "file=%s,format=raw,if=ide,index=0,media=disk"
                % sg.DISK,
                "-boot", "order=d", "-m", "256M",
                "-serial", "stdio",
                "-monitor", "unix:%s,server,nowait" % sg.MON,
                "-display", "vnc=:11",
                "-no-reboot",
                "-netdev",
                "user,id=net0,hostfwd=tcp::%d-:8080" % HOST_FWD,
                "-device", "e1000,netdev=net0",
                "-d", "cpu_reset,int", "-D", sg.DEBUG_LOG]
        self.proc = subprocess.Popen(
            args, stdin=slave_fd, stdout=slave_fd,
            stderr=subprocess.DEVNULL, close_fds=True)
        os.close(slave_fd)
        self.mon = None
        for _ in range(50):
            try:
                s = socket.socket(socket.AF_UNIX,
                                  socket.SOCK_STREAM)
                s.settimeout(5)
                s.connect(sg.MON)
                self.mon = s
                break
            except OSError:
                time.sleep(0.2)
        if self.mon is None:
            raise Failure("monitor socket not available")


def attach_mouse(b):
    shot_dir = os.path.join(ROOT, "build", "shots-firewall")
    os.makedirs(shot_dir, exist_ok=True)

    def screendump(name):
        path = os.path.join(shot_dir, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    b.screendump = screendump

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2)
        b.hmp("mouse_button 0")
        time.sleep(0.5)

    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)


class Handler(BaseHTTPRequestHandler):
    count = 0

    def do_GET(self):
        Handler.count += 1
        body = b"FWTEST-OK\n"
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


def login(b):
    b.wait_for("PrismOS login", 40, "login screen")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")


def fetch_guest(b):
    return b.cmd_output(
        "fetch 10.0.2.2:%d /" % HOST_HTTP, timeout=40)


def open_firewall(b):
    for _ in range(3):
        b.mouse_to(550, 776)
        b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens")
            break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")
    for _ in range(11):
        b.key("down", 0.6)
    for _ in range(3):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: Firewall Manager", 20,
               "launcher picks Firewall Manager")
    b.wait_for("firewall: opened", 20, "enter hook")


def type_text(b, text):
    for ch in text:
        b.key("dot" if ch == "." else ch, 0.25)


def hits_of(out, needle):
    for line in out.splitlines():
        if needle in line:
            m = re.search(r"hits=(\d+)", line)
            if m:
                return int(m.group(1))
    return -1


def main():
    os.chdir(ROOT)
    server = HTTPServer(("127.0.0.1", HOST_HTTP), Handler)
    threading.Thread(target=server.serve_forever,
                     daemon=True).start()
    sg.make_disk()
    b = Boot()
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

    b = Boot()
    attach_mouse(b)
    try:
        login(b)
        # 1. No rules: outbound fetch works.
        out = fetch_guest(b)
        check("FWTEST-OK" in out,
              "fetch works with no rules: %r" % out[:80])
        before = Handler.count

        # 2. Add deny-out tcp 10.0.2.2:18102 in the GUI.
        open_firewall(b)
        b.key("a", 0.8)
        b.key("down", 0.5)
        b.key("down", 0.5)
        b.key("down", 0.5)
        type_text(b, "10.0.2.2")
        b.key("down", 0.5)
        type_text(b, str(HOST_HTTP))
        b.key("ret", 1.0)
        b.wait_for("firewall: fw-add [on] deny out tcp "
                   "peer=10.0.2.2/32 port=%d" % HOST_HTTP,
                   20, "GUI rule added")
        check(True, "deny-out rule added from the GUI")
        b.key("esc", 1.0)
        out = b.cmd_output("echo FW_BACK")
        check("FW_BACK" in out, "Esc back to terminal")

        # 3. Outbound is really stopped.
        out = fetch_guest(b)
        check("FWTEST-OK" not in out and
              "fetch failed" in out,
              "fetch blocked by deny-out rule: %r"
              % out[:80])
        check(Handler.count == before,
              "host server saw no new request")
        out = b.cmd_output("fw list")
        check(hits_of(out, "deny out tcp") >= 1,
              "rule hit count grew: %r" % out[:160])

        # 4. Disable in the GUI: traffic passes again.
        open_firewall(b)
        b.key("spc", 0.8)
        b.wait_for("firewall: fw-disable", 20,
                   "GUI disable")
        b.key("esc", 1.0)
        time.sleep(0.5)
        out = fetch_guest(b)
        check("FWTEST-OK" in out,
              "fetch works with rule disabled")
        # Re-enable from the shell, then delete.
        out = b.cmd_output("fw on 1")
        check("rule enabled" in out, "fw on works")
        out = fetch_guest(b)
        check("fetch failed" in out,
              "fetch blocked again after re-enable")
        out = b.cmd_output("fw del 1")
        check("rule deleted" in out, "fw del works")
        out = fetch_guest(b)
        check("FWTEST-OK" in out,
              "fetch works after rule deletion")

        # 5. Inbound: deny-in tcp service port 8080.
        out = b.cmd_output(
            "fw rule in deny tcp any 8080")
        check("rule added" in out, "deny-in rule added")
        b.send("serve 8080 8")
        b.wait_for("serve: listening on port 8080", 30,
                   "guest listening")
        blocked = False
        try:
            with socket.create_connection(
                    ("127.0.0.1", HOST_FWD), timeout=4) as c:
                c.sendall(b"GET /x HTTP/1.0\r\n\r\n")
                c.settimeout(3)
                data = c.recv(4096)
                blocked = b"Hello" not in data
        except OSError:
            blocked = True
        check(blocked,
              "host connection stopped by deny-in rule")
        b.wait_for("serve: no connection (timeout)", 30,
                   "serve timed out with no connection")
        b.wait_for("prismos> ", 20, "prompt")
        out = b.cmd_output("fw list")
        check(hits_of(out, "deny in tcp") >= 1,
              "inbound rule hit count grew: %r"
              % out[:160])
        b.cmd_output("fw del 1")
        b.send("serve 8080 20")
        b.wait_for("serve: listening on port 8080", 30,
                   "guest listening again")
        with urllib.request.urlopen(
                "http://127.0.0.1:%d/one" % HOST_FWD,
                timeout=15) as resp:
            body = resp.read().decode("utf-8", "replace")
        check("Hello from PrismOS!" in body,
              "host reaches guest server after deletion")
        b.wait_for("serve: request /one", 20,
                   "request logged")
        b.wait_for("serve: no connection (timeout)", 40,
                   "serve ends after idle timeout")
        b.wait_for("prismos> ", 20, "prompt")

        # 6. Default policies.
        out = b.cmd_output("fw default in deny")
        check("default in = deny" in out,
              "default-in deny set")
        out = fetch_guest(b)
        check("FWTEST-OK" in out,
              "established reply passes default-deny in")
        out = b.cmd_output("fw default out deny")
        check("default out = deny" in out,
              "default-out deny set")
        out = fetch_guest(b)
        check("fetch failed" in out,
              "fetch stopped by default-deny out")
        out = b.cmd_output("fw list")
        check("default in=deny out=deny" in out,
              "fw list shows both defaults deny")
        b.cmd_output("fw default out allow")
        b.cmd_output("fw default in allow")
        out = fetch_guest(b)
        check("FWTEST-OK" in out,
              "fetch works after defaults restored")

        # 7. Audit records exist for the changes.
        out = b.cmd_output("audit")
        check("fw-" in out,
              "audit log has firewall events: %r"
              % out[:200])

        # 8. Persistence across reboot.
        out = b.cmd_output(
            "fw rule out deny tcp 10.0.2.2 %d" % HOST_HTTP)
        check("rule added" in out, "rule for persistence")
        b.cmd_output("sync")
    finally:
        b.stop()

    b = Boot()
    try:
        login(b)
        out = b.cmd_output("fw list")
        check("deny out tcp peer=10.0.2.2/32" in out,
              "rule persisted across reboot: %r"
              % out[:160])
        out = fetch_guest(b)
        check("fetch failed" in out,
              "persisted rule still blocks after reboot")
        b.cmd_output("fw clear")
        out = fetch_guest(b)
        check("FWTEST-OK" in out,
              "fetch works after fw clear")

        # 9. Legacy fw.txt (one IPv4 per line).
        b.cmd_output("echo 10.0.2.2 > fw.txt")
        b.cmd_output("sync")
    finally:
        b.stop()

    b = Boot()
    try:
        login(b)
        out = b.cmd_output("fw list")
        check("deny both any peer=10.0.2.2/32" in out,
              "legacy fw.txt loaded as drop rule: %r"
              % out[:160])
        out = b.cmd_output("ping 10.0.2.2", timeout=30)
        check("blocked by the firewall" in out,
              "legacy rule blocks ping: %r" % out[:120])
        b.cmd_output("fw clear")
        out = b.cmd_output("ping 10.0.2.2", timeout=30)
        check("3/3 replies" in out,
              "ping works after clearing legacy rule")
    finally:
        b.stop()
        server.shutdown()
    print("FIREWALL TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (Failure, sg.SettingsGuiTestFailure) as e:
        print("FIREWALL TEST FAILED:", e)
        sys.exit(1)
