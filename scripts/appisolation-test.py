#!/usr/bin/env python3
"""PrismOS built-in app isolation test.

Verifies the GUI-session isolation (kernel/guisess.c):

  1. `appisol test` starts the crash-test guest in its own
     address space, lets it draw, then makes it fault on
     purpose. The fault must kill only the session; the
     shell must still answer afterwards.
  2. The Clock app (Ctrl+L) runs isolated: its start is
     logged by the guest itself, the big time and the
     selected tab render on screen, and toggling the alarm
     from the guest reaches the shell-side alarm service.
  3. The Calendar app (F7) runs isolated: the month grid
     and today's accent frame render.
  4. The Paint app (Ctrl+A) runs isolated: Space paints a
     cell (guest log), F6 saves paint.bmp (guest log), and
     the white canvas renders.
  5. The Contacts app (Ctrl+B) runs isolated: a contact is
     added through the guest's own input stages (the guest
     logs the save), renders in the list, and is deleted
     again (guest log).
  6. The Photos app (F9) runs isolated: the thumbnail grid
     renders with the selection frame, Enter opens the
     viewer (the picture replaces the grid on screen), zoom
     and rotate are logged by the guest, and W sets the
     wallpaper through the shell service (shell log).
  7. The Notifications panel opens isolated by clicking
     the wallpaper toast: the history entry renders with
     its accent marker, and the Clear-all button empties
     the history (shell log).
  8. The Music app (F10) runs isolated: the track list
     renders, Enter plays the track through the shell
     audio service (shell log, runs to the end), and the
     volume key shrinks the guest's volume bar.
  9. The Recorder app (Ctrl+Q) runs isolated: the title
     renders, and Enter reaches the shell recorder
     service, which honestly reports that this VM has
     no recording device (shell log).
 10. The Camera app (Ctrl+J) runs isolated: with no USB
     camera in this VM the guest renders the "no camera"
     screen, and Enter/C (start/capture attempts) are
     handled without a crash.
 11. The Video app (Ctrl+V) runs isolated: the shell
     finds the frames, the HUD renders in the guest,
     Space plays and pauses through the shell video
     service (shell log, frame audio included).
 12. The Cards app (F11) runs isolated: the game menu
     tiles render, key 1 selects blackjack (guest log),
     n deals a hand (cards render), Esc returns to the
     menu (guest-side), and key 2 starts draw poker
     (guest log) whose d draw settles the hand (guest
     result log).
 13. The Sheet app (Ctrl+O) runs isolated: the grid and
     the selected cell render, typing 42 and Enter commits
     the cell (the value renders), s saves sheet.csv
     (guest log), and g toggles the chart (guest log).
 14. The Slides app (Ctrl+P) runs isolated: the header
     and slide list render, Ctrl+P again enters the
     slideshow (the big title renders), Esc leaves the
     show, Ctrl+N adds a slide (its list tile renders
     selected), and F6 saves slides.txt (guest log).
 15. The Shooter app (F12) runs isolated: the 3D view
     renders (far-wall pixels, HUD, enemy in dark red),
     Space fires and hits the enemy straight ahead
     (guest log), and n starts a new game (guest log).
 16. The Files app (F2) runs isolated: the list renders,
     a text file opens in the viewer (Esc returns to the
     list, guest-side), a file is created / renamed /
     trashed / restored through the shell-side file
     operations (the shell logs match the built-in app),
     the trash is entered from the sidebar (guest log),
     and Esc in the list exits the guest.
 17. The Notes app (F5) runs isolated: typing edits the
     note, F6 saves note.txt (verified through the
     shell), and Japanese input through the shell-side
     IME bridge commits kanji into the saved note.
 18. The Editor app (Ctrl+T) runs isolated: typing
     appends, F6 saves, Ctrl+G opens another file by
     name, and a protected file is refused by the
     shell-side check (guest log).
 19. The Docs app (Ctrl+D) runs isolated: the sample
     document renders (H1 in accent), typing edits it,
     \ + 1 formats a line as H1, F6 saves doc.txt
     (verified through the shell), Esc + reopen reloads
     the saved content, Japanese input commits through
     the IME bridge, and Ctrl+E / Ctrl+R round-trip a
     real .docx in the guest.
 20. The Store app (Ctrl+K) runs isolated: the title
     and the empty-state buttons render, the server
     form opens through the shell-side service and
     saves store.conf unchanged, 'r' fetches the real
     catalog from the host HTTP server (the fetch and
     the parse run shell-side), 'i' installs the signed
     package through the shell-side verified install
     (the corrupted package is refused), 'u' uninstalls
     and reinstalls it, the device-apps view toggles
     Calendar through the shell-side app management,
     and after Esc the installed app really runs from
     the shell.
 21. The Mail app (Ctrl+M) runs isolated: the account
     is configured through the shell command (config and
     the wrapped password stay shell-side; the guest
     never sees the password), 'r' receives from the
     fixture POP3 server (the network runs shell-side),
     the message renders in the list and opens in the
     viewer, '/' filters the list (logged by the
     shell-side sync), 'c' composes with a Japanese
     subject through the IME bridge and sends through
     the fixture SMTP server (the host reads the
     accepted message back), 'f' cycles to the Sent
     folder with the archived copy, and after Esc +
     reopen the received message is still listed (the
     message store is shell-side).
 22. The Settings app (F3) runs isolated: the guest
     renders all pages from the shell-side snapshot
     (state and permission judgments stay shell-side),
     '2' changes the accent through the shell-side key
     dispatch and settings.txt is written shell-side,
     Esc + reopen restarts the guest with the new
     accent still in effect, the accounts form opens
     and Esc cancels it through the hook, and on the
     security page a staged change cannot be saved
     without an admin PIN (the PIN dialog refuses
     shell-side, so settings.txt stays unchanged).
 23. The Browser app (F4) runs isolated: the guest
     renders the shell-side snapshot (fetch/parse/layout
     and all state stay shell-side), a page is fetched
     from the fixture HTTP server and its styled heading
     renders in the guest, Tab + Enter follows the link
     to page 2, Ctrl+T opens a second tab, the history
     file records both pages shell-side, Ctrl+D adds a
     bookmark that lands in bookmarks.txt, the Clear
     panel with only the History scope selected empties
     browser_history.txt and leaves the bookmark intact,
     and after Esc + reopen the current page still
     renders (the browser state is shell-side).
 24. The Terminal runs isolated (started at boot, as
     the terminal is the boot landing mode): commands
     execute shell-side and the output renders in the
     guest, the shell-side history records the commands
     (the `history` command lists them), PgUp scrolls
     the shell-side scrollback, crashing the terminal
     guest falls back to the built-in terminal with the
     shell still working, and leaving + returning
     restarts the guest.
 25. The Installer app (Ctrl+I) runs isolated: the
     guest renders the shell-side snapshot (steps, disk
     info and all judgments stay shell-side; this boot
     has no disk attached, so the diskless path is
     exercised — the full install flow through the
     isolated installer is verified by installer-test),
     Enter advances to the disk step through the
     shell-side key dispatch, Esc leaves to the
     terminal (the desktop's global Esc handling
     preempts the installer's own step-back — a
     pre-existing in-shell behavior, measured on the
     pre-batch tree and mirrored unchanged), crashing
     the suspended installer guest is contained, and
     reopening restarts the guest.
 26. The Policy Editor app (Ctrl+Y) runs isolated: the
     guest renders the shell-side snapshot (values,
     saves and permission checks stay shell-side;
     opening is admin-only), arrow keys move the
     selection and change values through the shell-side
     key dispatch, S saves to settings.txt (verified
     from the shell, then restored), Esc leaves to the
     terminal (the desktop's global Esc handling
     preempts the editor's own exit — the same
     pre-existing behavior as the installer), crashing
     the suspended policy guest is contained, and
     reopening restarts the guest.
 27. The Task Manager app (Ctrl+S) runs isolated: the
     guest renders the shell-side session ledger and
     measured memory (the ending of sessions from the
     guest is verified by taskmgr-test), Esc leaves to
     the terminal, crashing the suspended taskmgr guest
     is contained, and reopening restarts the guest.
 28. The Audit Log Viewer app (Ctrl+X) runs isolated:
     the guest renders the shell-side audit log and the
     hash-chain verification result (scrolling and
     re-verifying are verified by auditviewer-test),
     Esc leaves to the terminal, crashing the suspended
     auditviewer guest is contained, and reopening
     restarts the guest.
 29. With all twenty-seven app sessions alive (suspended),
     the crash test runs again and still passes — one
     app's death does not disturb the others or the
     shell.

Usage: python3 scripts/appisolation-test.py
  (exit code 0 = passed; the store section also uses
  the cryptography library for ML-DSA package signing,
  like scripts/store-test.py)
"""

import os
import pty
import select
import socket
import struct
import subprocess
import sys
import termios
import threading
import time
import tty
from http.server import BaseHTTPRequestHandler, HTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "build", "prismos.iso")
LOG = os.path.join(ROOT, "build", "appisolation-test.log")
MON = os.path.join(ROOT, "build", "qemu-monitor-appisol.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-appisol")

QEMU = "qemu-system-x86_64"
ACCENT = (0x4C, 0xC2, 0xFF)  # default accent 0x4CC2FF

# --- Store section fixtures (same shape as store-test.py):
# a host HTTP server on 10.0.2.2:8377 serves the trust
# root, a catalog, one correctly signed package (payload
# = the hello compat guest) and one with a corrupted
# signature.
STORE_PORT = 8377


def _store_files():
    from cryptography.hazmat.primitives.asymmetric import mldsa
    from cryptography.hazmat.primitives import serialization

    sk = mldsa.MLDSA44PrivateKey.generate()
    pk = sk.public_key()
    pk_bytes = pk.public_bytes(serialization.Encoding.Raw,
                               serialization.PublicFormat.Raw)

    def build_pkg(name, file, version, payload, corrupt=False):
        sig = bytearray(sk.sign(payload))
        if corrupt:
            sig[100] ^= 0xFF
        hdr = f"name={name}\nfile={file}\nversion={version}\n".encode()
        return (b"PRISMPK1" + struct.pack("<II", len(hdr),
                                          len(payload))
                + hdr + bytes(sig) + payload)

    with open(os.path.join(ROOT, "build", "compat", "hello.elf"),
              "rb") as fh:
        hello = fh.read()
    return {
        "/store.pub": pk_bytes,
        "/catalog.txt": b"helloapp 1.0 helloapp.pkg\n"
                        b"evilapp 9.9 evilapp.pkg\n",
        "/helloapp.pkg": build_pkg("helloapp", "helloapp.elf",
                                   "1.0", hello),
        "/evilapp.pkg": build_pkg("evilapp", "evilapp.elf",
                                  "9.9", hello, corrupt=True),
    }


# --- Browser section fixture: a plain HTTP server on
# 10.0.2.2:8380 with two linked pages (styled headings so
# the render is measurable in pixels).
BROWSER_PORT = 8380
BROWSER_PAGE1 = ("<html><head><title>Iso Page One</title>\n"
                 "<style>\n"
                 "h1 { color: #FF0000; }\n"
                 "</style></head>\n"
                 "<body>\n"
                 "<h1>Iso Heading One</h1>\n"
                 "<p>First fixture page body.</p>\n"
                 "<p><a href=\"page2.html\">Go to page two</a></p>\n"
                 "</body></html>\n")
BROWSER_PAGE2 = ("<html><head><title>Iso Page Two</title>\n"
                 "<style>\n"
                 "h1 { color: #0000FF; }\n"
                 "</style></head>\n"
                 "<body>\n"
                 "<h1>Iso Heading Two</h1>\n"
                 "<p>Second fixture page body.</p>\n"
                 "</body></html>\n")


def start_browser_server():
    files = {"/page1.html": BROWSER_PAGE1.encode(),
             "/page2.html": BROWSER_PAGE2.encode()}

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            data = files.get(self.path)
            if data is None:
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(200)
            self.send_header("Content-Type", "text/html")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *args):
            pass

    server = HTTPServer(("0.0.0.0", BROWSER_PORT), Handler)
    threading.Thread(target=server.serve_forever,
                     daemon=True).start()
    return server


def start_store_server():
    files = _store_files()

    class Handler(BaseHTTPRequestHandler):
        def do_GET(self):
            data = files.get(self.path)
            if data is None:
                self.send_response(404)
                self.send_header("Content-Length", "0")
                self.end_headers()
                return
            self.send_response(200)
            self.send_header("Content-Length", str(len(data)))
            self.end_headers()
            self.wfile.write(data)

        def log_message(self, *args):
            pass

    server = HTTPServer(("0.0.0.0", STORE_PORT), Handler)
    threading.Thread(target=server.serve_forever,
                     daemon=True).start()
    return server


# --- Mail section fixtures (plain, same shape as
# scripts/mail-test.py): an SMTP server that stores the
# accepted message to a file the test reads back, and a
# POP3 server seeded with one message.
MAIL_SMTP_PORT = 2526
MAIL_POP3_PORT = 1111
MAIL_SEED = ("From: alice@example.jp\r\n"
             "To: prism@prismos.local\r\n"
             "Subject: IsolationHello\r\n"
             "Date: Sat, 22 Nov 2026 09:00:00 -0000\r\n"
             "\r\n"
             "Body from the fixture server.\r\n")
MAIL_SMTP_FILE = os.path.join(ROOT, "build",
                              "mail-smtp-received.txt")


class MailSmtpServer(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.sock = socket.socket(socket.AF_INET,
                                  socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET,
                             socket.SO_REUSEADDR, 1)
        self.sock.bind(("0.0.0.0", MAIL_SMTP_PORT))
        self.sock.listen(5)
        self.sock.settimeout(1.0)
        self.running = True

    def run(self):
        while self.running:
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            try:
                self.handle(conn)
            except OSError:
                pass
            finally:
                try:
                    conn.close()
                except OSError:
                    pass

    def handle(self, conn):
        conn.settimeout(10.0)
        f = conn.makefile("rwb", buffering=0)
        f.write(b"220 PrismOS test mail ready\r\n")
        data_lines = []
        in_data = False
        while True:
            raw = f.readline()
            if not raw:
                return
            line = raw.decode("utf-8", "replace").rstrip("\r\n")
            upper = line.upper()
            if in_data:
                if line == ".":
                    in_data = False
                    with open(MAIL_SMTP_FILE, "w") as out:
                        out.write("\n".join(data_lines) + "\n")
                    data_lines = []
                    f.write(b"250 OK queued\r\n")
                else:
                    data_lines.append(line)
                continue
            if upper.startswith("EHLO") or \
                    upper.startswith("HELO"):
                f.write(b"250-localhost\r\n250 HELP\r\n")
            elif upper.startswith("MAIL FROM:"):
                f.write(b"250 OK\r\n")
            elif upper.startswith("RCPT TO:"):
                f.write(b"250 OK\r\n")
            elif upper == "DATA":
                in_data = True
                f.write(b"354 End data with "
                        b"<CR><LF>.<CR><LF>\r\n")
            elif upper == "QUIT":
                f.write(b"221 Bye\r\n")
                return
            else:
                f.write(b"250 OK\r\n")

    def stop(self):
        self.running = False
        try:
            self.sock.close()
        except OSError:
            pass


class MailPop3Server(threading.Thread):
    def __init__(self):
        super().__init__(daemon=True)
        self.messages = [MAIL_SEED]
        self.deleted = set()
        self.sock = socket.socket(socket.AF_INET,
                                  socket.SOCK_STREAM)
        self.sock.setsockopt(socket.SOL_SOCKET,
                             socket.SO_REUSEADDR, 1)
        self.sock.bind(("0.0.0.0", MAIL_POP3_PORT))
        self.sock.listen(5)
        self.sock.settimeout(1.0)
        self.running = True

    def run(self):
        while self.running:
            try:
                conn, _ = self.sock.accept()
            except socket.timeout:
                continue
            except OSError:
                return
            try:
                self.handle(conn)
            except OSError:
                pass
            finally:
                try:
                    conn.close()
                except OSError:
                    pass

    def handle(self, conn):
        conn.settimeout(10.0)
        f = conn.makefile("rwb", buffering=0)
        f.write(b"+OK PrismOS test mail ready\r\n")
        authed = False
        while True:
            raw = f.readline()
            if not raw:
                return
            line = raw.decode("utf-8", "replace").rstrip("\r\n")
            upper = line.upper()
            if upper.startswith("USER "):
                f.write(b"+OK\r\n")
            elif upper.startswith("PASS "):
                authed = True
                f.write(b"+OK logged in\r\n")
            elif not authed:
                f.write(b"-ERR not logged in\r\n")
            elif upper == "STAT":
                live = [i for i in range(len(self.messages))
                        if i not in self.deleted]
                total = sum(len(self.messages[i]) for i in live)
                f.write(("+OK %d %d\r\n"
                         % (len(live), total)).encode())
            elif upper == "LIST":
                live = [i for i in range(len(self.messages))
                        if i not in self.deleted]
                f.write(("+OK %d messages\r\n"
                         % len(live)).encode())
                for i in live:
                    f.write(("%d %d\r\n"
                             % (i + 1,
                                len(self.messages[i]))).encode())
                f.write(b".\r\n")
            elif upper.startswith("RETR "):
                try:
                    n = int(line.split(" ", 1)[1])
                except (ValueError, IndexError):
                    f.write(b"-ERR bad number\r\n")
                    continue
                if n < 1 or n > len(self.messages) or \
                        (n - 1) in self.deleted:
                    f.write(b"-ERR no such message\r\n")
                    continue
                msg = self.messages[n - 1]
                f.write(("+OK %d octets\r\n" % len(msg)).encode())
                for mline in msg.split("\r\n"):
                    if mline.startswith("."):
                        mline = "." + mline
                    f.write((mline + "\r\n").encode())
                f.write(b".\r\n")
            elif upper.startswith("DELE "):
                try:
                    n = int(line.split(" ", 1)[1])
                except (ValueError, IndexError):
                    f.write(b"-ERR bad number\r\n")
                    continue
                if 1 <= n <= len(self.messages):
                    self.deleted.add(n - 1)
                f.write(b"+OK deleted\r\n")
            elif upper == "QUIT":
                f.write(b"+OK bye\r\n")
                return
            elif upper == "NOOP":
                f.write(b"+OK\r\n")
            else:
                f.write(b"-ERR unknown command\r\n")

    def stop(self):
        self.running = False
        try:
            self.sock.close()
        except OSError:
            pass


class Failure(Exception):
    pass


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    if not data.startswith(b"P6\n"):
        raise Failure("screenshot %s is not a P6 PPM" % path)
    rest = data[3:]
    parts = []
    i = 0
    while len(parts) < 3:
        while i < len(rest) and rest[i:i + 1].isspace():
            i += 1
        j = i
        while j < len(rest) and not rest[j:j + 1].isspace():
            j += 1
        parts.append(rest[i:j])
        i = j
    width, height = int(parts[0]), int(parts[1])
    i += 1
    raw = rest[i:i + width * height * 3]
    if len(raw) < width * height * 3:
        raise Failure("screenshot %s is truncated" % path)
    return width, height, raw


def px(raw, width, x, y):
    i = (y * width + x) * 3
    return raw[i], raw[i + 1], raw[i + 2]


def count_near(raw, width, height, x0, y0, x1, y1, target, tol=24):
    n = 0
    for y in range(max(0, y0), min(height, y1)):
        for x in range(max(0, x0), min(width, x1)):
            r, g, b = px(raw, width, x, y)
            if (abs(r - target[0]) <= tol and
                    abs(g - target[1]) <= tol and
                    abs(b - target[2]) <= tol):
                n += 1
    return n


def count_whiteish(raw, width, height, x0, y0, x1, y1):
    n = 0
    for y in range(max(0, y0), min(height, y1)):
        for x in range(max(0, x0), min(width, x1)):
            r, g, b = px(raw, width, x, y)
            if r > 200 and g > 200 and b > 200:
                n += 1
    return n


class Boot:
    def __init__(self):
        self.buf = bytearray()
        self.pos = 0
        self.log = open(LOG, "wb")
        m, s = pty.openpty()
        tty.setraw(s)
        a = termios.tcgetattr(s)
        a[3] &= ~(termios.ECHO | termios.ICANON)
        termios.tcsetattr(s, termios.TCSANOW, a)
        self.master = m
        if os.path.exists(MON):
            os.unlink(MON)
        self._qemu_err_path = MON + ".stderr"
        self._qemu_err = open(self._qemu_err_path, "wb")
        # NOTE: "-accel kvm:tcg" is invalid syntax and QEMU
        # exits immediately (run #10: monitor socket never
        # appeared). The fallback list form is
        # "-machine accel=kvm:tcg": KVM when /dev/kvm is
        # usable, TCG otherwise.
        accel = (["-machine", "accel=kvm:tcg"]
                 if os.environ.get("PRISM_QEMU_ACCEL") == "kvm"
                 else [])
        self.proc = subprocess.Popen(
            [QEMU] + accel + ["-cdrom", ISO, "-boot", "d",
             "-m", "256M",
             "-serial", "stdio",
             "-monitor", "unix:%s,server,nowait" % MON,
             "-display", "vnc=:" + os.environ.get("PRISM_TEST_VNC", "11"),
             "-netdev", "user,id=net0",
             "-device", "e1000,netdev=net0",
             "-device", "sb16,audiodev=snd0",
             "-audiodev", "none,id=snd0",
             "-no-reboot"],
            stdin=s, stdout=s, stderr=self._qemu_err,
            close_fds=True)
        os.close(s)
        self.mon = None
        for _ in range(50):
            if self.proc.poll() is not None:
                break
            try:
                sock = socket.socket(socket.AF_UNIX,
                                     socket.SOCK_STREAM)
                sock.settimeout(5)
                sock.connect(MON)
                self.mon = sock
                break
            except OSError:
                time.sleep(0.2)
        if self.mon is None:
            self._qemu_err.flush()
            err = ""
            try:
                with open(self._qemu_err_path, "rb") as f:
                    err = f.read()[-500:].decode("utf-8",
                                                 "replace")
            except OSError:
                pass
            raise Failure(
                "monitor socket not available "
                "(qemu rc=%s, stderr=%r)"
                % (self.proc.poll(), err))

    def pump(self, timeout):
        end = time.time() + timeout
        while time.time() < end:
            r, _, _ = select.select([self.master], [], [], 0.25)
            if self.master in r:
                try:
                    data = os.read(self.master, 65536)
                except OSError:
                    data = b""
                if data:
                    self.buf += data
                    self.log.write(data)
                    self.log.flush()
                    return True
        return False

    # CI runners are slower than a local host (TCG, shared
    # CPU): PRISM_TEST_DELAY_SCALE stretches fixed input
    # delays and condition-wait timeouts there. Assertions
    # are unchanged; a real failure still fails, just later.
    _scale = float(os.environ.get("PRISM_TEST_DELAY_SCALE", "1"))

    def wait_for(self, needle, timeout=60):
        end = time.time() + timeout * self._scale
        while time.time() < end:
            idx = self.buf.find(needle.encode(), self.pos)
            if idx >= 0:
                self.pos = idx + len(needle)
                return
            self.pump(1)
        raise Failure("timeout waiting for %r; tail=%r" %
                      (needle, bytes(self.buf[-400:])))

    def send(self, text):
        os.write(self.master, (text + "\n").encode())
        time.sleep(0.3 * self._scale)

    def cmd_output(self, cmd, timeout=20):
        """Run a shell command and return its output
        (same approach as the settings GUI test). Call
        only while the terminal is in front: while an app
        is shown, serial input goes to the app."""
        self.send(cmd)
        self.wait_for(cmd, timeout)
        start = self.pos
        self.wait_for("prismos> ", timeout)
        return bytes(self.buf[start:self.pos - 9]).decode(
            "utf-8", "replace")

    def hmp(self, cmd):
        self.mon.sendall((cmd + "\n").encode("ascii"))
        time.sleep(0.1)
        try:
            self.mon.recv(4096)
        except socket.timeout:
            pass

    def key(self, name, delay=0.5):
        self.hmp("sendkey %s" % name)
        time.sleep(delay * self._scale)

    def mouse_move(self, dx, dy):
        self.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5 * self._scale)

    def mouse_click(self):
        # A short press can fall entirely between two guest
        # polls under load (the guest edge-detects the polled
        # button state), losing the click; hold it longer,
        # like the power-menu test does.
        self.hmp("mouse_button 1")
        time.sleep(1.2 * self._scale)
        self.hmp("mouse_button 0")
        time.sleep(0.5 * self._scale)

    def find_cursor(self, raw, w, h):
        # The cursor is a white staircase arrow: row r starts
        # with r+1 white pixels and a non-white pixel after.
        # Text glyphs do not match that signature.
        def white(x, y):
            if x < 0 or y < 0 or x >= w or y >= h:
                return False
            r, g, b = px(raw, w, x, y)
            return r > 200 and g > 200 and b > 200
        for y in range(0, h - 6):
            for x in range(0, w - 6):
                if not white(x, y) or white(x + 1, y):
                    continue
                ok = True
                for r in range(1, 6):
                    for c in range(0, r + 1):
                        if not white(x + c, y + r):
                            ok = False
                            break
                    if not ok or white(x + r + 1, y + r):
                        ok = False
                        break
                if ok:
                    return (x, y)
        return None

    def mouse_to(self, x, y):
        # Closed-loop absolute move (same approach as the
        # desktop test): locate the cursor on screen and
        # correct until it arrives, dead-reckoning from the
        # last known position when the arrow pattern cannot
        # be seen. The arrow is invisible on a bright photo,
        # so first slam the cursor into the top-left corner:
        # relative moves clamp at the screen edge, which
        # makes (0, 0) a known starting point.
        for _ in range(8):
            self.mouse_move(-200, -200)
        est = (0, 0)
        # Under load the dumped cursor lags one move behind
        # the commanded stream (measured), so keep each step
        # within one PS/2 packet (<=120 px) and, once the
        # target seems reached, flush any residual motion
        # with a +-1 px round trip and confirm the real
        # position on a fresh dump before returning. The
        # arrival condition (+-3 px) is unchanged.
        settled = 0
        for _ in range(48):
            _w, _h, raw = self.screendump("mouse-find.ppm")
            pos = self.find_cursor(raw, _w, _h)
            if pos is not None:
                est = pos
            dx = x - est[0]
            dy = y - est[1]
            if abs(dx) <= 3 and abs(dy) <= 3:
                if settled:
                    return
                settled = 1
                self.mouse_move(1, 0)
                self.mouse_move(-1, 0)
                continue
            settled = 0
            mx = max(-120, min(120, dx))
            my = max(-120, min(120, dy))
            self.mouse_move(mx, my)
            est = (max(0, min(_w - 1, est[0] + mx)),
                   max(0, min(_h - 1, est[1] + my)))
        raise Failure("mouse did not reach (%d, %d)" % (x, y))

    def screendump(self, name):
        # Borrowers of Boot (backup/devmgr/...) never create
        # SHOT_DIR; on a fresh checkout QEMU then cannot
        # write the dump and the test dies in seconds.
        os.makedirs(SHOT_DIR, exist_ok=True)
        path = os.path.join(SHOT_DIR, name)
        if os.path.exists(path):
            os.unlink(path)
        self.hmp("screendump %s" % path)
        # QEMU writes the PPM asynchronously; on a slow CI
        # runner a fixed sleep reads a half-written file
        # ("truncated"). Poll until the PPM parses whole;
        # the assertion on its contents is unchanged.
        deadline = time.time() + 15 * self._scale
        last = None
        while time.time() < deadline:
            try:
                return read_ppm(path)
            except (Failure, OSError, ValueError) as e:
                last = e
                time.sleep(0.2)
        raise Failure("screendump %s never completed: %r"
                      % (name, last))

    def stop(self):
        try:
            self.mon.close()
        except OSError:
            pass
        if self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(timeout=5)
        os.close(self.master)
        self.log.close()


def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)


def root_rows(b):
    """Rebuild the Files app's root row order from `ls`:
    directory rows keep their scan positions, file rows
    are name-sorted among themselves (the same rule the
    app uses; the files GUI test relies on it too)."""
    out = b.cmd_output("ls")
    rows = []
    for line in out.replace("\r", "").split("\n"):
        line = line.strip()
        if line and all(c.isalnum() or c in "._-/" for c in line):
            rows.append(line)
    files = sorted(r for r in rows if not r.endswith("/"))
    it = iter(files)
    return [r if r.endswith("/") else next(it) for r in rows]


def select_row(b, idx):
    # The selection persists across app switches and can
    # sit anywhere in a ~200-row list, so sweep well past
    # the top (extra Ups clamp at row 0).
    for _ in range(220):
        b.key("up", 0.12)
    for _ in range(idx):
        b.key("down", 0.2)


_KEYMAP = {".": "dot", "-": "minus", "_": "shift-minus",
           "@": "shift-2", ":": "shift-semicolon",
           "/": "slash"}


def type_name(b, name):
    for ch in name:
        b.key(_KEYMAP.get(ch, ch), 0.12)


def clear_and_type(b, old_len, name):
    for _ in range(old_len + 2):
        b.key("backspace", 0.12)
    type_name(b, name)
    b.key("ret", 0.4)


def open_launcher(b):
    # Start click can be lost under load; retry a
    # few times (same approach as the power-menu
    # test). The launcher must still open.
    for _try in range(3):
        b.mouse_to(550, 776)
        b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8)
            return
        except Failure:
            if _try == 2:
                raise


def main():
    os.makedirs(SHOT_DIR, exist_ok=True)
    if not os.path.exists(ISO):
        print("MISSING: ISO not found: %s" % ISO)
        return 1
    store_server = start_store_server()
    browser_server = start_browser_server()
    mail_smtp = MailSmtpServer()
    mail_smtp.start()
    mail_pop3 = MailPop3Server()
    mail_pop3.start()
    b = Boot()
    try:
        b.wait_for("desktop: ready", 90)
        b.wait_for("prismos> ", 30)
        print("ok: booted to the shell")

        # 1. Crash containment of a session guest.
        b.send("appisol test")
        b.wait_for("appisol: self-test starting", 20)
        b.wait_for("appcrash: test guest alive (isolated)", 20)
        # The test guest is no real app, so every delegation
        # hook must refuse it by caller check (hijack guard).
        b.wait_for("appcrash: hijack attempts all refused", 20)
        check(True, "foreign delegation hooks all refused")
        b.wait_for("appisol: test guest is running isolated", 20)
        b.wait_for("appcrash: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("appisol: self-test PASSED", 20)
        check(True, "guest fault contained to its session")
        b.wait_for("prismos> ", 20)
        b.send("ver")
        b.wait_for("prismos> ", 20)
        check(True, "shell still answers after the guest fault")

        # Window geometry (same computation as the kernel).
        w, h, raw = b.screendump("00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x            # content (surface) origin
        cy0 = win_y + 32       # below the title bar

        # 2. Clock (isolated): Ctrl+L.
        b.key("ctrl-l", 1.0)
        b.wait_for("guisess: session started for app-clock.elf",
                   20)
        b.wait_for("clock: isolated app started", 20)
        check(True, "clock session started")
        w, h, raw = b.screendump("01-clock.ppm")
        tab_n = count_near(raw, w, h, cx0 + 8, cy0 + 40,
                           cx0 + 300, cy0 + 80, ACCENT, 40)
        check(tab_n > 100,
              "clock selected tab renders in accent (%d px)" % tab_n)
        time_n = count_whiteish(raw, w, h, cx0 + 100, cy0 + 90,
                                cx0 + win_w - 100, cy0 + 200)
        check(time_n > 100,
              "clock big time renders (%d px)" % time_n)
        # Alarm tab: Tab, then Space toggles the alarm on.
        b.key("tab", 0.8)
        b.key("spc", 0.8)
        b.wait_for("clock: alarm on", 20)
        check(True, "guest key reached the alarm service")
        b.key("spc", 0.8)
        b.wait_for("clock: alarm off", 20)
        check(True, "alarm toggled back off")

        # 3. Calendar (isolated): F7.
        b.key("f7", 1.0)
        b.wait_for("guisess: session started for app-calendar.elf",
                   20)
        b.wait_for("calendar: isolated app started", 20)
        check(True, "calendar session started")
        w, h, raw = b.screendump("02-calendar.ppm")
        grid_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 60,
                                cx0 + 620, cy0 + 300)
        check(grid_n > 50,
              "calendar day numbers render (%d px)" % grid_n)
        today_n = count_near(raw, w, h, cx0 + 8, cy0 + 60,
                             cx0 + 620, cy0 + 300, ACCENT, 40)
        check(today_n > 10,
              "calendar today frame renders in accent (%d px)"
              % today_n)
        b.key("right", 0.8)  # next month, must not crash
        b.key("left", 0.8)

        # 4. Paint (isolated): Ctrl+A, Space paints, F6 saves.
        b.key("ctrl-a", 1.0)
        b.wait_for("guisess: session started for app-paint.elf",
                   20)
        b.wait_for("paint: isolated app started", 20)
        check(True, "paint session started")
        b.key("spc", 0.8)
        b.wait_for("paint: cell painted", 20)
        check(True, "paint guest painted a cell")
        b.key("f6", 0.8)
        b.wait_for("paint: saved paint.bmp", 20)
        check(True, "paint guest saved paint.bmp")
        w, h, raw = b.screendump("03-paint.ppm")
        canvas_n = count_whiteish(raw, w, h, cx0 + 16,
                                  cy0 + 70, cx0 + 700,
                                  cy0 + 400)
        check(canvas_n > 10000,
              "paint canvas renders white (%d px)" % canvas_n)

        # 5. Contacts (isolated): Ctrl+B. Add a contact
        #    through the guest's input stages, see it in the
        #    list, then delete it again.
        b.key("ctrl-b", 1.0)
        b.wait_for("guisess: session started for "
                   "app-contacts.elf", 20)
        b.wait_for("contacts: isolated app started", 20)
        check(True, "contacts session started")
        w, h, raw = b.screendump("04-contacts-empty.ppm")
        title_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                             cx0 + 300, cy0 + 30, ACCENT, 40)
        check(title_n > 20,
              "contacts title renders in accent (%d px)" % title_n)
        b.key("n", 0.6)
        b.key("shift-a", 0.3)
        b.key("d", 0.3)
        b.key("a", 0.3)
        b.key("ret", 0.6)
        for digit in "1234":
            b.key(digit, 0.3)
        b.key("ret", 0.8)
        b.wait_for("contacts: saved", 20)
        check(True, "contacts guest saved a new contact")
        w, h, raw = b.screendump("05-contacts-entry.ppm")
        name_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 38,
                                cx0 + 200, cy0 + 58)
        check(name_n > 5,
              "contact name renders in the list (%d px)" % name_n)
        b.key("d", 0.8)
        b.wait_for("contacts: deleted", 20)
        check(True, "contacts guest deleted the contact")
        w, h, raw = b.screendump("06-contacts-cleared.ppm")
        name_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 38,
                                cx0 + 200, cy0 + 58)
        check(name_n < 3,
              "contact row is gone after delete (%d px)" % name_n)

        # 6. Photos (isolated): F9. The grid renders, Enter
        #    opens the viewer, zoom/rotate are guest-logged,
        #    and W sets the wallpaper (shell log). The cursor
        #    is parked where the toast will appear so the
        #    next step can click it before it fades.
        b.key("f9", 1.0)
        b.wait_for("guisess: session started for app-photos.elf",
                   20)
        b.wait_for("photos: isolated app started", 20)
        check(True, "photos session started")
        w, h, raw = b.screendump("07-photos-list.ppm")
        frame_n = count_near(raw, w, h, cx0 + 8, cy0 + 40,
                             cx0 + 128, cy0 + 140, ACCENT, 40)
        check(frame_n > 200,
              "photos selected tile frame renders (%d px)"
              % frame_n)
        b.key("ret", 1.0)
        w2, h2, view = b.screendump("08-photos-view.ppm")
        diff = 0
        for yy in range(cy0 + 100, min(h2, cy0 + 400)):
            for xx in range(cx0 + 100, min(w2, cx0 + 600)):
                a = px(raw, w, xx, yy)
                c = px(view, w2, xx, yy)
                if (abs(a[0] - c[0]) > 30 or
                        abs(a[1] - c[1]) > 30 or
                        abs(a[2] - c[2]) > 30):
                    diff += 1
        check(diff > 5000,
              "photos viewer picture replaces the grid (%d px)"
              % diff)
        b.key("shift-equal", 0.8)
        b.wait_for("photos: zoom 1", 20)
        check(True, "photos guest zoomed in")
        b.key("r", 0.8)
        b.wait_for("photos: rotate 90", 20)
        check(True, "photos guest rotated the picture")
        b.mouse_to(w - 76, 62)
        b.key("w", 0.8)
        b.wait_for("photos: wallpaper set to prism.bmp", 20)
        check(True, "photos guest set the wallpaper")

        # 7. Notifications (isolated): click the toast body
        #    (parked cursor, right side but clear of the
        #    close zone) to open the history panel.
        #    A single click can be lost under load: the guest
        #    edge-detects the polled button state, and the
        #    toast's hit rectangle is only registered once
        #    the toast has been drawn. Retry the click while
        #    waiting, like a user would (the power-menu test
        #    retries launcher clicks for the same reason).
        #    The check itself (the click opens the history)
        #    is unchanged.
        for attempt in range(3):
            b.mouse_click()
            try:
                b.wait_for("notify: open history", 6)
                break
            except Failure:
                if attempt == 2:
                    raise
        b.wait_for("guisess: session started for app-notif.elf",
                   20)
        b.wait_for("notif: isolated app started", 20)
        check(True, "notif session started from the toast")
        w, h, raw = b.screendump("09-notif.ppm")
        icon_n = count_near(raw, w, h, cx0 + 8, cy0 + 40,
                            cx0 + 30, cy0 + 56, ACCENT, 40)
        check(icon_n > 50,
              "notif entry marker renders in accent (%d px)"
              % icon_n)
        entry_n = count_whiteish(raw, w, h, cx0 + 30, cy0 + 40,
                                 cx0 + 500, cy0 + 56)
        check(entry_n > 3,
              "notif entry text renders (%d px)" % entry_n)
        b.key("down", 0.6)  # scroll: clamps, must not crash
        b.mouse_to(cx0 + win_w - 40, cy0 + 16)
        b.mouse_click()
        b.wait_for("notify: history cleared", 20)
        check(True, "notif guest cleared the history")
        w, h, raw = b.screendump("10-notif-empty.ppm")
        icon_n = count_near(raw, w, h, cx0 + 8, cy0 + 40,
                            cx0 + 30, cy0 + 56, ACCENT, 40)
        check(icon_n < 10,
              "notif list is empty after clear (%d px)" % icon_n)
        b.key("esc", 1.0)  # back to the terminal

        # 8. Music (isolated): F10. Enter plays through the
        #    shell audio service; Space pauses.
        b.key("f10", 1.0)
        b.wait_for("guisess: session started for app-music.elf",
                   20)
        b.wait_for("music: isolated app started", 20)
        check(True, "music session started")
        w, h, raw = b.screendump("11-music.ppm")
        # The device line is drawn in accent only when the
        # SB16 was found (the shell checks at launch and the
        # guest renders the state it is given).
        dev_n = count_near(raw, w, h, cx0 + 8, cy0 + 26,
                           cx0 + 320, cy0 + 42, ACCENT, 40)
        check(dev_n > 20,
              "music device line renders in accent (%d px)"
              % dev_n)
        track_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 56,
                                 cx0 + 400, cy0 + 72)
        check(track_n > 5,
              "music track row renders (%d px)" % track_n)
        b.key("ret", 1.0)
        b.wait_for("music: playing melody.wav", 20)
        check(True, "music guest started playback")
        # Playback completion advances in guest time and
        # stretches in wall-clock under load (measured past
        # 20 s); the condition is unchanged, only the wait.
        b.wait_for("music: play done", 90)
        check(True, "playback ran to the end in the shell")
        # Volume down: the guest's volume bar (accent fill)
        # must shrink. melody.wav is ~0.15 s, far too short
        # to pause mid-play, so the volume change is the
        # state-change check for the audio service.
        win_h2 = (h - 48 - 44) * 72 // 100
        rows2 = (win_h2 - 32 - 16) // 16
        by2 = cy0 + 8 + (rows2 - 4) * 16
        bar = (cx0 + win_w - 194, by2 + 2,
               cx0 + win_w - 98, by2 + 16)
        w, h, raw = b.screendump("12-music-vol100.ppm")
        vol_before = count_near(raw, w, h, bar[0], bar[1],
                                bar[2], bar[3], ACCENT, 40)
        b.key("minus", 0.8)
        w, h, raw = b.screendump("13-music-vol90.ppm")
        vol_after = count_near(raw, w, h, bar[0], bar[1],
                               bar[2], bar[3], ACCENT, 40)
        check(vol_before - vol_after >= 30,
              "music guest volume bar shrank (%d -> %d px)"
              % (vol_before, vol_after))

        # 9. Recorder (isolated): Ctrl+Q. Enter tries to
        #    record; this VM has no capture device, and the
        #    shell service says so honestly.
        b.key("ctrl-q", 1.0)
        b.wait_for("guisess: session started for "
                   "app-recorder.elf", 20)
        b.wait_for("recorder: isolated app started", 20)
        b.wait_for("recorder: opened", 20)
        check(True, "recorder session started")
        w, h, raw = b.screendump("14-recorder.ppm")
        title_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                             cx0 + 300, cy0 + 30, ACCENT, 40)
        check(title_n > 20,
              "recorder title renders in accent (%d px)"
              % title_n)
        b.key("right", 0.6)  # length 2 -> 3 s, must not crash
        b.key("ret", 1.0)
        b.wait_for("recorder: no device", 20)
        check(True, "recorder guest reached the shell service")
        w, h, raw = b.screendump("15-recorder-nodev.ppm")
        status_n = count_whiteish(raw, w, h, cx0 + 8,
                                  cy0 + 8 + 6 * 16,
                                  cx0 + 500, cy0 + 8 + 7 * 16)
        check(status_n > 5,
              "recorder status line renders (%d px)" % status_n)

        # 10. Camera (isolated): Ctrl+J. No USB camera in
        #     this VM, so the guest renders the honest
        #     "no camera" screen; start/capture attempts
        #     must not crash it.
        b.key("ctrl-j", 1.0)
        b.wait_for("guisess: session started for "
                   "app-camera.elf", 20)
        b.wait_for("camera: isolated app started", 20)
        b.wait_for("camera: opened", 20)
        check(True, "camera session started")
        w, h, raw = b.screendump("16-camera.ppm")
        msg_n = count_whiteish(raw, w, h, cx0 + 8,
                               cy0 + 8 + 3 * 16,
                               cx0 + 400, cy0 + 8 + 4 * 16)
        check(msg_n > 5,
              "camera no-device message renders (%d px)"
              % msg_n)
        b.key("ret", 0.8)  # start attempt: no camera, no-op
        b.key("c", 0.8)    # capture attempt: status only
        w, h, raw = b.screendump("17-camera-after.ppm")
        msg_n = count_whiteish(raw, w, h, cx0 + 8,
                               cy0 + 8 + 3 * 16,
                               cx0 + 400, cy0 + 8 + 4 * 16)
        check(msg_n > 5,
              "camera screen survives start/capture (%d px)"
              % msg_n)

        # 11. Video (isolated): Ctrl+V. The shell rebuilds
        #     the frame list; Space plays (with the first
        #     frame's audio) and pauses, all through the
        #     shell video service.
        b.key("ctrl-v", 1.0)
        b.wait_for("video: clip vid 24 frames", 20)
        b.wait_for("guisess: session started for "
                   "app-video.elf", 20)
        b.wait_for("video: isolated app started", 20)
        check(True, "video session started")
        w, h, raw = b.screendump("18-video.ppm")
        hud_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                           cx0 + 400, cy0 + 24, ACCENT, 40)
        check(hud_n > 20,
              "video HUD renders in accent (%d px)" % hud_n)
        b.key("spc", 1.0)
        b.wait_for("video: play", 20)
        check(True, "video guest started playback")
        b.wait_for("video: audio frame", 20)
        check(True, "frame audio plays in the shell")
        b.key("spc", 1.0)
        b.wait_for("video: pause", 20)
        check(True, "video guest paused playback")
        b.key("n", 0.8)  # next frame, must not crash
        w, h, raw = b.screendump("19-video-frame2.ppm")
        hud_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                           cx0 + 400, cy0 + 24, ACCENT, 40)
        check(hud_n > 20,
              "video HUD still renders after seek (%d px)"
              % hud_n)

        # 12. Cards (isolated): F11. The menu tiles render,
        #     1 selects blackjack and n deals (guest logs),
        #     Esc goes back to the guest's menu, and 2 + d
        #     plays draw poker to a result (guest log).
        b.key("f11", 1.0)
        b.wait_for("guisess: session started for "
                   "app-cards.elf", 20)
        b.wait_for("cards: isolated app started", 20)
        check(True, "cards session started")
        w, h, raw = b.screendump("20-cards-menu.ppm")
        tile_n = count_whiteish(raw, w, h, cx0 + 40, cy0 + 45,
                                cx0 + 92, cy0 + 110)
        check(tile_n > 500,
              "cards menu tile renders its card (%d px)"
              % tile_n)
        b.key("1", 0.8)
        b.wait_for("cards: game Blackjack", 20)
        check(True, "cards guest selected blackjack")
        b.key("n", 1.0)
        w, h, raw = b.screendump("21-cards-dealt.ppm")
        hand_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 180,
                                cx0 + 320, cy0 + 345)
        check(hand_n > 500,
              "blackjack hands render in the guest (%d px)"
              % hand_n)
        b.key("esc", 0.8)
        b.key("2", 0.8)
        b.wait_for("cards: game Draw Poker", 20)
        b.wait_for("cards: poker new game", 20)
        check(True, "cards guest returned to menu, poker dealt")
        b.key("d", 1.0)
        b.wait_for("cards: poker you=", 20)
        check(True, "cards guest settled the poker hand")

        # 13. Sheet (isolated): Ctrl+O. The grid renders
        #     with the selected cell in accent, typing edits
        #     the cell, s saves through the guest's file
        #     service (guest log), g toggles the chart.
        b.key("ctrl-o", 1.0)
        b.wait_for("guisess: session started for "
                   "app-sheet.elf", 20)
        b.wait_for("sheet: isolated app started", 20)
        check(True, "sheet session started")
        w, h, raw = b.screendump("22-sheet-grid.ppm")
        sel_n = count_near(raw, w, h, cx0 + 50, cy0 + 50,
                           cx0 + 140, cy0 + 62, ACCENT, 40)
        check(sel_n > 200,
              "sheet selected cell renders in accent (%d px)"
              % sel_n)
        b.key("4", 0.4)
        b.key("2", 0.4)
        b.key("ret", 0.8)  # commit the cell
        w, h, raw = b.screendump("23-sheet-value.ppm")
        val_n = count_whiteish(raw, w, h, cx0 + 50, cy0 + 48,
                               cx0 + 140, cy0 + 64)
        check(val_n > 5,
              "sheet cell value 42 renders (%d px)" % val_n)
        b.key("s", 0.8)
        b.wait_for("sheet: saved sheet.csv", 20)
        check(True, "sheet guest saved sheet.csv")
        b.key("g", 0.8)
        b.wait_for("sheet: chart on", 20)
        b.key("g", 0.8)
        b.wait_for("sheet: chart off", 20)
        check(True, "sheet guest toggled the chart")

        # 14. Slides (isolated): Ctrl+P. The header and the
        #     slide list render, F6 saves (guest log),
        #     Ctrl+N adds a slide, and Ctrl+P again (the
        #     launch action) enters the slideshow in the
        #     guest; Esc leaves it.
        b.key("ctrl-p", 1.0)
        b.wait_for("guisess: session started for "
                   "app-slides.elf", 20)
        b.wait_for("slides: isolated app started", 20)
        check(True, "slides session started")
        w, h, raw = b.screendump("24-slides-edit.ppm")
        head_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                            cx0 + 300, cy0 + 24, ACCENT, 40)
        check(head_n > 20,
              "slides header renders in accent (%d px)"
              % head_n)
        b.key("ctrl-p", 1.0)  # toggle into the slideshow
        w, h, raw = b.screendump("25-slides-show.ppm")
        show_n = count_near(raw, w, h, cx0 + 8, cy0 + 40,
                            cx0 + 600, cy0 + 90, ACCENT, 40)
        check(show_n > 100,
              "slideshow big title renders in accent (%d px)"
              % show_n)
        b.key("esc", 0.8)  # back to the editor (guest-side)
        b.key("ctrl-n", 0.8)
        w, h, raw = b.screendump("26-slides-new.ppm")
        # The third tile (selected) carries an accent frame;
        # its exact y depends on the runtime cell height,
        # so count the accent frame over the band it must
        # fall in.
        tile_n = count_near(raw, w, h, cx0 + 8, cy0 + 150,
                            cx0 + 148, cy0 + 240, ACCENT, 40)
        check(tile_n > 100,
              "slides new slide tile renders selected (%d px)"
              % tile_n)
        b.key("f6", 0.8)
        b.wait_for("slides: saved slides.txt", 20)
        check(True, "slides guest saved slides.txt")

        # 15. Shooter (isolated): F12. The 3D view renders
        #     with far-wall pixels and the HUD, the enemy
        #     straight ahead is visible, Space hits it
        #     (guest log), and n starts a new game.
        b.key("f12", 1.0)
        b.wait_for("guisess: session started for "
                   "app-shooter.elf", 20)
        b.wait_for("shooter: isolated app started", 20)
        check(True, "shooter session started")
        w, h, raw = b.screendump("27-shooter-view.ppm")
        # Content height is win_h - 32 (title bar); the HUD
        # text sits at content y surf_h - 28.
        wall_n = count_near(raw, w, h, cx0, cy0,
                            cx0 + win_w, cy0 + win_h - 32,
                            (61, 28, 21), 30)
        check(wall_n > 50,
              "shooter 3D walls render in the guest (%d px)"
              % wall_n)
        hud_n = count_whiteish(raw, w, h, cx0 + 8,
                               cy0 + win_h - 62, cx0 + 600,
                               cy0 + win_h - 40)
        check(hud_n > 20, "shooter HUD renders (%d px)" % hud_n)
        foe_n = count_near(raw, w, h, cx0, cy0,
                           cx0 + win_w, cy0 + win_h - 32,
                           (139, 26, 26), 24)
        check(foe_n > 100,
              "shooter enemy visible ahead (%d px)" % foe_n)
        b.key("spc", 0.8)
        b.wait_for("shooter: hit!", 20)
        check(True, "shooter guest shot the enemy ahead")
        b.key("n", 0.8)
        b.wait_for("shooter: new game", 20)
        check(True, "shooter guest started a new game")

        # 16. Files (isolated): F2. The list renders, a
        #     text file opens in the viewer, and create /
        #     rename / trash / restore run through the
        #     shell-side operations (the shell logs match
        #     the built-in app). Esc in the list exits.
        b.key("f1", 1.0)
        b.send("echo hello viewer > isoview.txt")
        b.wait_for("prismos> ", 20)
        b.send("echo data > isofile1.txt")
        b.wait_for("prismos> ", 20)
        rows = root_rows(b)
        check("isoview.txt" in rows, "view target listed by ls")
        b.key("f2", 1.0)
        b.wait_for("guisess: session started for "
                   "app-files.elf", 20)
        b.wait_for("files: isolated app started", 20)
        check(True, "files session started")
        w, h, raw = b.screendump("28-files-list.ppm")
        list_n = count_whiteish(raw, w, h, cx0 + 200, cy0 + 60,
                                cx0 + win_w - 60, cy0 + 300)
        check(list_n > 100,
              "files list renders (%d px)" % list_n)
        # View the text file; Esc returns to the list
        # (guest-side, the session stays alive).
        select_row(b, rows.index("isoview.txt"))
        b.key("ret", 1.0)
        w, h, raw = b.screendump("29-files-view.ppm")
        view_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 40,
                                cx0 + 400, cy0 + 60)
        check(view_n > 10,
              "files viewer renders the text (%d px)" % view_n)
        b.key("esc", 0.8)
        # Create a file through the guest prompt; the
        # operation itself runs in the shell (shell log).
        b.key("n", 0.5)
        type_name(b, "isofile3.txt")
        b.key("ret", 0.5)
        b.wait_for("files: created isofile3.txt", 20)
        check(True, "files guest created a file (shell op)")
        # Rename it (prefilled prompt, cleared first).
        b.key("f1", 1.0)
        rows = root_rows(b)
        b.key("f2", 1.0)
        select_row(b, rows.index("isofile1.txt"))
        b.key("r", 0.5)
        clear_and_type(b, len("isofile1.txt"), "isofile2.txt")
        b.wait_for("files: renamed isofile1.txt -> "
                   "isofile2.txt", 20)
        check(True, "files guest renamed the file (shell op)")
        # Trash it.
        b.key("f1", 1.0)
        rows = root_rows(b)
        b.key("f2", 1.0)
        select_row(b, rows.index("isofile2.txt"))
        b.key("d", 0.5)
        b.wait_for("files: trashed isofile2.txt", 20)
        check(True, "files guest trashed the file (shell op)")
        # Enter the trash from the sidebar (places index 1:
        # row 2 of the sidebar) and restore the file.
        side_y = cy0 + 8 + 2 * 16 + 24 + 12
        b.mouse_to(cx0 + 30, side_y)
        b.mouse_click()
        b.wait_for("[app] files: cd trash", 20)
        check(True, "files guest entered the trash")
        b.key("down", 0.5)
        b.key("r", 0.5)
        b.wait_for("files: restored isofile2.txt", 20)
        check(True, "files guest restored the file (shell op)")
        # Esc in the list exits the guest to the terminal.
        b.key("esc", 1.0)
        b.send("ver")
        b.wait_for("prismos> ", 20)
        check(True, "files guest exited to the terminal")
        # Reopen Files so its session is alive (suspended)
        # for the final crash-containment step.
        b.key("f2", 1.0)
        b.wait_for("guisess: session started for "
                   "app-files.elf", 20)
        check(True, "files session restarted")

        # 17. Notes (isolated): F5. Typing edits the note,
        #     F6 saves it through the guest's file service
        #     (verified through the shell), and Japanese
        #     input goes through the shell-side IME bridge:
        #     F9 turns the IME on (the bridge notifies like
        #     the built-in one), "kanji" + Space + Enter
        #     commits the kanji, and the saved note.txt
        #     must contain it.
        b.key("f5", 1.0)
        b.wait_for("guisess: session started for "
                   "app-notes.elf", 20)
        b.wait_for("notes: isolated app started", 20)
        check(True, "notes session started")
        w, h, raw = b.screendump("30-notes.ppm")
        title_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                             cx0 + 300, cy0 + 30, ACCENT, 40)
        check(title_n > 20,
              "notes title renders in accent (%d px)" % title_n)
        for ch in "Hi notes":
            b.key("shift-h" if ch == "H" else
                  "spc" if ch == " " else ch, 0.25)
        w, h, raw = b.screendump("31-notes-typed.ppm")
        text_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 60,
                                cx0 + 400, cy0 + 90)
        check(text_n > 10,
              "notes typed text renders (%d px)" % text_n)
        b.key("f6", 0.8)
        b.key("f1", 1.0)
        b.send("cat note.txt")
        b.wait_for("Hi notes", 20)
        check(True, "notes guest saved note.txt")
        b.wait_for("prismos> ", 20)
        # IME through the bridge.
        b.key("f5", 1.0)
        b.key("ret", 0.5)  # new line for the kanji
        b.key("f9", 0.8)
        b.wait_for("notify: IME on", 20)
        check(True, "IME bridge toggled on with notification")
        for ch in "kanji":
            b.key(ch, 0.3)
        b.key("spc", 0.8)   # convert to the first candidate
        w, h, raw = b.screendump("32-notes-ime.ppm")
        panel_n = count_near(raw, w, h, cx0 + 8, cy0 + 200,
                             cx0 + 400, cy0 + win_h - 40, ACCENT, 40)
        check(panel_n > 50,
              "notes IME candidate panel renders in the "
              "guest (%d px)" % panel_n)
        b.key("ret", 0.8)   # commit
        b.wait_for("ime: commit", 20)
        check(True, "IME bridge committed the conversion")
        b.key("f9", 0.5)
        b.key("f6", 0.8)
        b.key("f1", 1.0)
        b.send("cat note.txt")
        b.wait_for("漢字", 20)
        check(True, "notes guest saved the committed kanji")
        b.wait_for("prismos> ", 20)
        # Reopen Notes so its session stays alive.
        b.key("f5", 1.0)
        b.key("f1", 1.0)

        # 18. Editor (isolated): Ctrl+T. Typing appends,
        #     F6 saves edit.txt (verified through the
        #     shell), Ctrl+G opens another file by name,
        #     and a protected file is refused by the
        #     shell-side check (guest log) without losing
        #     the current buffer.
        b.key("ctrl-t", 1.0)
        b.wait_for("guisess: session started for "
                   "app-editor.elf", 20)
        b.wait_for("editor: isolated app started", 20)
        check(True, "editor session started")
        w, h, raw = b.screendump("33-editor.ppm")
        head_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                            cx0 + 300, cy0 + 30, ACCENT, 40)
        check(head_n > 20,
              "editor header renders in accent (%d px)" % head_n)
        for ch in "hello editor":
            b.key("spc" if ch == " " else ch, 0.25)
        b.key("f6", 0.8)
        b.wait_for("editor: saved", 20)
        check(True, "editor guest saved edit.txt")
        b.key("f1", 1.0)
        b.send("cat edit.txt")
        b.wait_for("hello editor", 20)
        check(True, "edit.txt holds the typed text")
        b.wait_for("prismos> ", 20)
        b.key("ctrl-t", 1.0)
        b.key("ctrl-g", 0.8)
        clear_and_type(b, len("edit.txt"), "isoedit.txt")
        b.wait_for("editor: opened file", 20)
        check(True, "editor guest opened isoedit.txt")
        type_name(b, "iso-x")
        b.key("f6", 0.8)
        b.wait_for("editor: saved", 20)
        b.key("f1", 1.0)
        b.send("cat isoedit.txt")
        b.wait_for("iso-x", 20)
        check(True, "isoedit.txt holds its own text")
        b.wait_for("prismos> ", 20)
        # Protected files cannot be opened via the guest.
        b.key("ctrl-t", 1.0)
        b.key("ctrl-g", 0.8)
        clear_and_type(b, len("isoedit.txt"), "settings.txt")
        b.wait_for("editor: protected file refused", 20)
        check(True, "editor guest refused a protected file")
        b.key("f1", 1.0)

        # 19. Docs (isolated): Ctrl+D. The sample document
        #     loads (its H1 renders big in accent), typing
        #     edits it, \ + 1 formats the current line as
        #     H1, F6 saves doc.txt through the guest's
        #     checked write path (verified through the
        #     shell), Esc ends the guest and reopening
        #     reloads the saved content from disk, Japanese
        #     input goes through the IME bridge, and
        #     Ctrl+E / Ctrl+R round-trip a real .docx
        #     through the guest's shared conversion code.
        #     The guest names only doc.txt / doc.docx and
        #     every name-taking call passes the shell-side
        #     protected-file check (the same dispatcher
        #     whose refusal the editor step proved with
        #     settings.txt).
        b.key("ctrl-d", 1.0)
        b.wait_for("guisess: session started for "
                   "app-docs.elf", 20)
        b.wait_for("docs: isolated app started", 20)
        check(True, "docs session started")
        w, h, raw = b.screendump("34-docs.ppm")
        title_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                             cx0 + 300, cy0 + 30, ACCENT, 40)
        check(title_n > 20,
              "docs title renders in accent (%d px)" % title_n)
        h1_n = count_near(raw, w, h, cx0 + 8, cy0 + 50,
                          cx0 + 600, cy0 + 130, ACCENT, 40)
        check(h1_n > 100,
              "docs sample H1 renders in accent (%d px)" % h1_n)
        for ch in "Hello Docs":
            b.key("shift-" + ch.lower() if ch.isupper() else
                  "spc" if ch == " " else ch, 0.25)
        b.key("ret", 0.5)
        for ch in "FormatMe":
            b.key("shift-" + ch.lower() if ch.isupper() else
                  ch, 0.25)
        w, h, raw = b.screendump("35-docs-typed.ppm")
        fmt0 = count_near(raw, w, h, cx0 + 8, cy0 + 50,
                          cx0 + 700, cy0 + win_h - 80, ACCENT, 40)
        b.key("backslash", 0.5)
        b.key("1", 0.8)
        w, h, raw = b.screendump("36-docs-h1.ppm")
        fmt1 = count_near(raw, w, h, cx0 + 8, cy0 + 50,
                          cx0 + 700, cy0 + win_h - 80, ACCENT, 40)
        check(fmt1 > fmt0 + 50,
              "docs format op made the line a heading "
              "(accent %d -> %d px)" % (fmt0, fmt1))
        b.key("f6", 0.8)
        b.wait_for("docs: saved doc.txt", 20)
        check(True, "docs guest saved doc.txt")
        b.key("f1", 1.0)
        b.send("cat doc.txt")
        b.wait_for("Hello Docs", 20)
        b.wait_for("# FormatMe", 20)
        check(True, "doc.txt holds the typed text and the "
                    "H1 marker")
        b.wait_for("prismos> ", 20)
        # Esc ends the guest; reopening reloads from disk.
        b.key("ctrl-d", 1.0)
        b.key("esc", 1.0)
        b.send("ver")
        b.wait_for("prismos> ", 20)
        check(True, "docs guest exited to the terminal")
        b.key("ctrl-d", 1.0)
        b.wait_for("docs: isolated app started", 20)
        w, h, raw = b.screendump("37-docs-reloaded.ppm")
        text_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 50,
                                cx0 + 700, cy0 + win_h - 80)
        check(text_n > 100,
              "docs reloaded the saved document (%d px)"
              % text_n)
        # IME through the bridge.
        b.key("ret", 0.5)  # new line for the kanji
        b.key("f9", 0.8)
        b.wait_for("notify: IME on", 20)
        check(True, "docs IME bridge toggled on")
        for ch in "kanji":
            b.key(ch, 0.3)
        b.key("spc", 0.8)   # convert to the first candidate
        w, h, raw = b.screendump("38-docs-ime.ppm")
        panel_n = count_near(raw, w, h, cx0 + 8, cy0 + 200,
                             cx0 + 400, cy0 + win_h - 40, ACCENT, 40)
        check(panel_n > 50,
              "docs IME candidate panel renders in the "
              "guest (%d px)" % panel_n)
        b.key("ret", 0.8)   # commit
        b.wait_for("ime: commit", 20)
        check(True, "docs IME bridge committed")
        b.key("f9", 0.5)
        b.key("f6", 0.8)
        b.wait_for("docs: saved doc.txt", 20)
        b.key("f1", 1.0)
        b.send("cat doc.txt")
        b.wait_for("漢字", 20)
        check(True, "docs guest saved the committed kanji")
        b.wait_for("prismos> ", 20)
        # .docx export + import round-trip in the guest.
        b.key("ctrl-d", 1.0)
        b.key("ctrl-e", 1.0)
        b.wait_for("docs: exported doc.docx", 20)
        check(True, "docs guest exported doc.docx")
        b.key("ctrl-r", 1.0)
        b.wait_for("docs: imported doc.docx", 20)
        check(True, "docs guest imported doc.docx")
        b.key("f1", 1.0)

        # 20. Store (isolated): Ctrl+K. The trust root is
        #     provisioned through the shell first (the same
        #     commands store-test.py uses). In the guest,
        #     the server form opens through the shell-side
        #     service (SERVER_GET logs the opening) and
        #     saving writes store.conf shell-side; 'r'
        #     fetches the catalog shell-side (network +
        #     parse stay out of the guest); 'i' installs
        #     through the shell-side signature-verified
        #     install — the corrupted package is refused;
        #     'u' uninstalls; the device-apps view toggles
        #     Calendar through the shell-side app
        #     management; and after Esc the installed app
        #     really runs from the shell.
        b.send("store server 10.0.2.2 %d /" % STORE_PORT)
        b.wait_for("store: server configured.", 20)
        b.send("store pubkey fetch 10.0.2.2 %d /store.pub"
               % STORE_PORT)
        b.wait_for("Type yes to trust this key: ", 30)
        b.send("yes")
        b.wait_for("store: trust root updated (fetched).", 30)
        b.wait_for("prismos> ", 20)
        check(True, "store trust root provisioned")
        b.key("ctrl-k", 1.0)
        b.wait_for("guisess: session started for "
                   "app-store.elf", 20)
        b.wait_for("store: isolated app started", 20)
        check(True, "store session started")
        w, h, raw = b.screendump("39-store-empty.ppm")
        title_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                             cx0 + 500, cy0 + 40, ACCENT, 40)
        check(title_n > 20,
              "store title renders in accent (%d px)" % title_n)
        btn_n = count_near(raw, w, h, cx0 + 8, cy0 + 70,
                           cx0 + 200, cy0 + 96, ACCENT, 40)
        check(btn_n > 50,
              "store empty-state buttons render (%d px)"
              % btn_n)
        # Server form through the guest: fields are
        # prefilled shell-side; saving them unchanged
        # rewrites store.conf through the admin-checked
        # shell-side save.
        b.key("o", 0.8)
        b.wait_for("store-ui: server form opened", 20)
        check(True, "store server form opened via guest")
        b.key("tab", 0.4)
        b.key("tab", 0.4)
        b.key("tab", 0.4)
        b.key("ret", 0.8)
        b.wait_for("store-ui: server configured", 20)
        check(True, "store server saved via guest")
        # Catalog fetch (shell-side network + parse).
        b.key("r", 0.8)
        b.wait_for("store-ui: catalog loaded", 30)
        check(True, "store catalog fetched via guest")
        w, h, raw = b.screendump("40-store-catalog.ppm")
        tile_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 40,
                                cx0 + 716, cy0 + 110)
        check(tile_n > 100,
              "store catalog tiles render (%d px)" % tile_n)
        # Install the signed package (shell-side verify).
        b.key("i", 0.8)
        b.wait_for("store: installed helloapp 1.0", 60)
        check(True, "store guest installed the signed app")
        # The corrupted package is refused shell-side.
        b.key("down", 0.5)
        b.key("i", 0.8)
        time.sleep(5)
        check(bytes(b.buf).find(
                  b"store: installed evilapp") < 0,
              "store guest refused the corrupted package")
        # Uninstall and reinstall the good one.
        b.key("up", 0.5)
        b.key("u", 0.8)
        b.wait_for("store-ui: uninstalled", 20)
        check(True, "store guest uninstalled the app")
        b.key("i", 0.8)
        b.wait_for("store: installed helloapp 1.0", 60)
        check(True, "store guest reinstalled the app")
        # Device-apps view: toggle Calendar shell-side.
        b.key("a", 0.8)
        b.wait_for("store-ui: device apps", 20)
        check(True, "store device-apps view opened")
        w, h, raw = b.screendump("41-store-apps.ppm")
        rows_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 40,
                                cx0 + 600, cy0 + 450)
        check(rows_n > 100,
              "store device-apps rows render (%d px)"
              % rows_n)
        for _ in range(5):
            b.key("down", 0.3)
        b.key("ret", 0.8)
        b.wait_for("apps: uninstalled Calendar", 20)
        check(True, "Calendar removed via store guest")
        b.key("ret", 0.8)
        b.wait_for("apps: reinstalled Calendar", 20)
        check(True, "Calendar reinstalled via store guest")
        b.key("a", 0.8)
        b.wait_for("store-ui: catalog", 20)
        # Esc ends the guest; the shell-side state stays.
        b.key("esc", 1.0)
        b.send("cat store-installed.txt")
        b.wait_for("helloapp", 20)
        check(True, "installed record survives the guest")
        b.wait_for("prismos> ", 20)
        b.send("run helloapp.elf")
        b.wait_for("Hello from the guest app!", 30)
        check(True, "app installed via guest really runs")
        b.wait_for("prismos> ", 20)
        b.send("cat store.conf")
        b.wait_for("10.0.2.2 %d /" % STORE_PORT, 20)
        check(True, "store.conf holds the GUI-saved server")
        b.wait_for("prismos> ", 20)
        # Reopening shows the shell-side catalog again.
        b.key("ctrl-k", 1.0)
        b.wait_for("store: isolated app started", 20)
        w, h, raw = b.screendump("42-store-reopen.ppm")
        tile_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 40,
                                cx0 + 716, cy0 + 110)
        check(tile_n > 100,
              "store catalog survives reopening (%d px)"
              % tile_n)
        b.key("esc", 1.0)

        # 21. Mail (isolated): Ctrl+M. The account is
        #     configured through the shell command first
        #     (config + wrapped password stay shell-side;
        #     the guest never sees the password). 'r'
        #     receives from the fixture POP3 server (the
        #     network runs shell-side), Enter opens the
        #     message, '/' filters the list (the
        #     shell-side sync logs it), 'c' composes —
        #     the subject takes Japanese through the IME
        #     bridge — and sending goes through the
        #     fixture SMTP server (the host reads the
        #     accepted message back). 'f' cycles to the
        #     Sent folder where the archived copy is
        #     listed, and after Esc + reopen the received
        #     message is still there (the store is
        #     shell-side).
        if os.path.exists(MAIL_SMTP_FILE):
            os.unlink(MAIL_SMTP_FILE)
        b.send("mail setup 10.0.2.2 %d 10.0.2.2 %d prism "
               "secret prism@prismos.local"
               % (MAIL_SMTP_PORT, MAIL_POP3_PORT))
        b.wait_for("mail: server configured.", 20)
        check(True, "mail account configured shell-side")
        b.key("ctrl-m", 1.0)
        b.wait_for("guisess: session started for "
                   "app-mail.elf", 20)
        b.wait_for("mail: isolated app started", 20)
        check(True, "mail session started")
        w, h, raw = b.screendump("43-mail-empty.ppm")
        fold_n = count_near(raw, w, h, cx0 + 8, cy0 + 48,
                            cx0 + 130, cy0 + 86, ACCENT, 40)
        check(fold_n > 1000,
              "mail folder pane renders (%d px)" % fold_n)
        # Receive from the fixture POP3 server; poll the
        # screen until the selected row (accent fill)
        # shows up in the list pane.
        b.key("r", 0.8)
        row_n = 0
        for _ in range(12):
            time.sleep(2)
            w, h, raw = b.screendump("44-mail-list.ppm")
            row_n = count_near(raw, w, h, cx0 + 150,
                               cy0 + 50, cx0 + 470, cy0 + 86,
                               ACCENT, 40)
            if row_n > 1000:
                break
        check(row_n > 1000,
              "received message row renders (%d px)" % row_n)
        # Open the message (the viewing header is drawn
        # in the accent colour).
        b.key("ret", 0.8)
        time.sleep(1.5)
        w, h, raw = b.screendump("45-mail-view.ppm")
        view_n = count_near(raw, w, h, cx0 + 8, cy0 + 8,
                            cx0 + 500, cy0 + 28, ACCENT, 40)
        check(view_n > 20,
              "message viewing header renders (%d px)"
              % view_n)
        b.key("esc", 0.8)  # back to the list
        # Search filter (logged by the shell-side sync),
        # then cleared again with an empty commit.
        b.key("slash", 0.5)
        type_name(b, "alice")
        b.key("ret", 0.8)
        b.wait_for("mail: filter alice", 20)
        check(True, "mail search filter applied via guest")
        b.key("slash", 0.5)
        for _ in range(8):
            b.key("backspace", 0.3)
        b.key("ret", 0.8)
        time.sleep(1)
        # Compose: To, then the subject in Japanese via
        # the IME bridge, then the body, then Send.
        b.key("c", 0.8)
        type_name(b, "bob@example.jp")
        b.key("tab", 0.4)
        b.key("f9", 0.6)
        type_name(b, "tegami")
        b.key("ret", 0.8)
        b.wait_for("ime: commit", 20)
        check(True, "IME commit reached the compose subject")
        b.key("f9", 0.6)
        b.key("tab", 0.4)
        type_name(b, "isolationbody")
        b.key("tab", 0.4)
        b.key("tab", 0.4)
        b.key("ret", 0.8)
        deadline = time.time() + 30
        sent_txt = ""
        while time.time() < deadline:
            if os.path.exists(MAIL_SMTP_FILE):
                with open(MAIL_SMTP_FILE) as fh:
                    sent_txt = fh.read()
                if "isolationbody" in sent_txt:
                    break
            time.sleep(0.5)
        check("isolationbody" in sent_txt and
              "bob@example.jp" in sent_txt,
              "SMTP fixture accepted the guest-composed mail")
        # The archived copy is listed in Sent.
        b.key("f", 0.8)
        b.wait_for("mail: folder Sent", 20)
        check(True, "folder cycle logged shell-side")
        time.sleep(1.5)
        w, h, raw = b.screendump("46-mail-sent.ppm")
        row_n = count_near(raw, w, h, cx0 + 150, cy0 + 50,
                           cx0 + 470, cy0 + 86, ACCENT, 40)
        check(row_n > 1000,
              "sent message listed in Sent (%d px)" % row_n)
        # Esc leaves the guest; the files stay shell-side.
        b.key("esc", 1.0)
        b.send("ls")
        b.wait_for("mail-0001.txt", 20)
        b.wait_for("sent-0001.txt", 20)
        check(True, "mail store files survive the guest")
        b.wait_for("prismos> ", 20)
        # Reopen: the session restarts, the shell-side
        # folder (Sent) and store are still there; cycle
        # back to Inbox and the received message is
        # listed again.
        b.key("ctrl-m", 1.0)
        b.wait_for("mail: isolated app started", 20)
        b.key("f", 0.8)
        b.wait_for("mail: folder Trash", 20)
        b.key("f", 0.8)
        b.wait_for("mail: folder Inbox", 20)
        w, h, raw = b.screendump("47-mail-reopen.ppm")
        row_n = count_near(raw, w, h, cx0 + 150, cy0 + 50,
                           cx0 + 470, cy0 + 86, ACCENT, 40)
        check(row_n > 1000,
              "received message still listed after reopen "
              "(%d px)" % row_n)
        b.key("esc", 1.0)

        # 22. Settings (isolated): F3. All state and
        #    permission judgments stay shell-side; the
        #    guest only renders the snapshot and forwards
        #    keys/clicks.
        b.key("f3", 1.0)
        b.wait_for("guisess: session started for "
                   "app-settings.elf", 20)
        b.wait_for("settings: isolated app started", 20)
        check(True, "settings session started")
        w, h, raw = b.screendump("48-settings-appearance.ppm")
        side_n = count_near(raw, w, h, cx0 + 4, cy0 + 44,
                            cx0 + 250, cy0 + 92, ACCENT, 40)
        check(side_n > 300,
              "settings sidebar selection renders (%d px)"
              % side_n)
        chip_n = count_near(raw, w, h, cx0 + 316, cy0 + 140,
                            cx0 + 356, cy0 + 180,
                            (0x7C, 0x5C, 0xFF), 24)
        check(chip_n > 400,
              "accent chip renders in the guest (%d px)"
              % chip_n)
        # Accent change through the shell-side key
        # dispatch; the save lands in settings.txt.
        b.key("2", 0.8)
        b.key("esc", 1.0)
        out = b.cmd_output("type settings.txt")
        check("accent=#7C5CFF" in out,
              "accent change saved shell-side: %r" % out[:60])
        # Reopen: a fresh guest, the violet accent is
        # still in effect (shell-side state).
        b.key("f3", 1.0)
        b.wait_for("settings: isolated app started", 20)
        w, h, raw = b.screendump("49-settings-violet.ppm")
        side_n = count_near(raw, w, h, cx0 + 4, cy0 + 44,
                            cx0 + 250, cy0 + 92,
                            (0x7C, 0x5C, 0xFF), 40)
        check(side_n > 300,
              "violet accent persists across guest restart "
              "(%d px)" % side_n)
        b.key("1", 0.8)  # back to the default accent
        # Accounts page: the PIN-change form opens, Esc
        # cancels it through the hook (shell-side modal
        # handling), and the list renders again.
        b.key("tab", 0.6)
        b.key("tab", 0.8)
        b.key("p", 0.8)
        w, h, raw = b.screendump("50-settings-acct-form.ppm")
        form_n = count_whiteish(raw, w, h, cx0 + 260,
                                cy0 + 30, cx0 + 700, cy0 + 200)
        check(form_n > 100,
              "account form renders in the guest (%d px)"
              % form_n)
        b.key("esc", 0.8)
        # Security page: stage a USB block, then try to
        # save. With no admin PIN set, the shell-side
        # PIN dialog refuses, so nothing is saved.
        b.key("tab", 0.8)
        b.key("right", 0.6)
        for _ in range(5):
            b.key("down", 0.3)
        rows = (win_h - 48) // 20
        st_n = 0
        # Enter が負荷時に取りこぼされることがあるため、
        # 拒否ステータスが出るまで数回押す。
        for _try in range(3):
            b.key("ret", 1.0)
            w, h, raw = b.screendump(
                "51-settings-sec-refused.ppm")
            st_n = count_near(raw, w, h, cx0 + 260,
                              cy0 + 8 + (rows - 3) * 20,
                              cx0 + 700,
                              cy0 + 8 + (rows - 2) * 20,
                              ACCENT, 40)
            if st_n > 10:
                break
        check(st_n > 10,
              "refusal status renders on the security page "
              "(%d px)" % st_n)
        # Walk the remaining pages; each renders.
        for _ in range(4):
            b.key("tab", 0.6)
        w, h, raw = b.screendump("52-settings-admin.ppm")
        adm_n = count_whiteish(raw, w, h, cx0 + 260, cy0 + 30,
                               cx0 + 760, cy0 + 300)
        check(adm_n > 50,
              "admin page renders in the guest (%d px)"
              % adm_n)
        b.key("esc", 1.0)
        out = b.cmd_output("type settings.txt")
        check("usb_media=block" not in out,
              "staged security change was not saved "
              "without a PIN")
        check("accent=#4CC2FF" in out,
              "accent restored shell-side: %r" % out[:60])

        # 23. Browser (isolated): F4. Fetch, parsing,
        #    layout and all state (tabs, history,
        #    bookmarks, cookies, clear scopes) stay
        #    shell-side; the guest renders the snapshot
        #    and forwards keys/clicks.
        b.key("f4", 1.0)
        b.wait_for("guisess: session started for "
                   "app-browser.elf", 20)
        b.wait_for("browser: isolated app started", 20)
        check(True, "browser session started")
        # Fetch page 1 from the fixture server (the
        # address bar starts with "example.com").
        clear_and_type(b, len("example.com"),
                       "10.0.2.2:%d/page1.html" % BROWSER_PORT)
        b.wait_for("browser: fetched http://10.0.2.2:%d/"
                   "page1.html" % BROWSER_PORT, 60)
        check(True, "page 1 fetched shell-side")
        time.sleep(1.5)
        w, h, raw = b.screendump("53-browser-page1.ppm")
        red_n = count_near(raw, w, h, cx0, cy0 + 40,
                           cx0 + 900, cy0 + 420,
                           (255, 0, 0), 24)
        check(red_n > 40,
              "page 1 styled heading renders in the guest "
              "(%d px)" % red_n)
        # Follow the link with Tab + Enter (the shell-side
        # focus/navigation runs through the hook).
        b.key("tab", 0.8)
        b.wait_for("browser: focus ", 20)
        b.key("ret", 0.8)
        b.wait_for("browser: fetched http://10.0.2.2:%d/"
                   "page2.html" % BROWSER_PORT, 60)
        check(True, "link followed to page 2")
        # A second tab fetches page 1 again.
        b.key("ctrl-t", 1.0)
        b.wait_for("browser: new tab", 20)
        clear_and_type(b, len("10.0.2.2:%d/page2.html"
                              % BROWSER_PORT),
                       "10.0.2.2:%d/page1.html" % BROWSER_PORT)
        b.wait_for("browser: fetched http://10.0.2.2:%d/"
                   "page1.html" % BROWSER_PORT, 60)
        check(True, "second tab fetched page 1")
        b.key("ctrl-w", 1.0)
        b.wait_for("browser: tab closed", 20)
        check(True, "second tab closed")
        # History is recorded shell-side.
        b.key("esc", 1.0)
        out = b.cmd_output("type browser_history.txt")
        check("page1.html" in out and "page2.html" in out,
              "history recorded shell-side: %r" % out[:120])
        # Reopen and bookmark the current page (page 2).
        b.key("f4", 1.0)
        b.wait_for("browser: isolated app started", 20)
        b.key("ctrl-d", 1.0)
        b.wait_for("browser: bookmark added ", 20)
        check(True, "bookmark added through the guest")
        b.key("esc", 1.0)
        out = b.cmd_output("type bookmarks.txt")
        check("page2.html" in out,
              "bookmark persisted shell-side: %r" % out[:120])
        # Clear panel: history scope only (cookies and
        # temp are toggled off), run from the guest.
        b.key("f4", 1.0)
        b.wait_for("browser: isolated app started", 20)
        b.mouse_to(690, 183)
        b.mouse_click()
        b.wait_for("browser: clear panel opened", 20)
        check(True, "clear panel opened through the guest")
        b.key("down", 0.6)   # Cookies row
        b.key("spc", 0.6)
        b.wait_for("browser: clear mask 5", 20)
        b.key("down", 0.6)   # Temporary files row
        b.key("spc", 0.6)
        b.wait_for("browser: clear mask 1", 20)
        b.key("down", 0.6)   # "Clear selected" row
        b.key("ret", 0.8)
        b.wait_for("browser: history cleared", 20)
        check(True, "history-only clear ran shell-side")
        b.key("esc", 1.0)
        out = b.cmd_output("type browser_history.txt")
        check("page1.html" not in out and
              "page2.html" not in out,
              "history file emptied by the clear: %r"
              % out[:120])
        out = b.cmd_output("type bookmarks.txt")
        check("page2.html" in out,
              "bookmark untouched by the history clear: %r"
              % out[:120])
        # Reopen once more: the current page (page 2)
        # still renders — the state is shell-side, only
        # the guest restarted.
        b.key("f4", 1.0)
        b.wait_for("browser: isolated app started", 20)
        time.sleep(1.5)
        w, h, raw = b.screendump("54-browser-reopen.ppm")
        blue_n = count_near(raw, w, h, cx0, cy0 + 40,
                            cx0 + 900, cy0 + 420,
                            (0, 0, 255), 24)
        check(blue_n > 40,
              "page 2 still renders after guest reopen "
              "(%d px)" % blue_n)
        b.key("esc", 1.0)

        # 24. Terminal (isolated): the session started at
        #    boot — the terminal is the boot landing mode,
        #    so no switch_mode ever ran for it. Commands
        #    execute shell-side and their output renders in
        #    the guest; the shell-side history records them
        #    (listed by the `history` command); PgUp moves
        #    the shell-side scrollback (the KEY hook logs
        #    it); crashing the terminal guest falls back to
        #    the built-in terminal and the shell keeps
        #    working; leaving and returning restarts the
        #    guest. (The boot-time start lines are already
        #    behind the wait cursor, so check the whole
        #    serial buffer for them.)
        check(b"guisess: session started for "
              b"app-terminal.elf" in b.buf,
              "terminal session started at boot")
        check(b"terminal: isolated app started" in b.buf,
              "terminal guest reported its start")
        out = b.cmd_output("echo TERMGUEST42")
        check("TERMGUEST42" in out,
              "command output returned through the guest: %r"
              % out[:120])
        time.sleep(1.0)
        w, h, raw = b.screendump("55-terminal.ppm")
        term_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                                cx0 + 900, cy0 + 400)
        check(term_n > 200,
              "terminal text renders in the guest (%d px)"
              % term_n)
        out = b.cmd_output("history")
        check("echo TERMGUEST42" in out,
              "shell-side history recorded the command: %r"
              % out[:200])
        # Scrollback: fill more than a screen, then PgUp
        # must move the shell-side view (the hook logs the
        # new offset), PgDn returns.
        for _ in range(3):
            b.send("help")
            b.wait_for("prismos> ", 30)
        b.key("pgup", 1.0)
        b.wait_for("terminal: scrollback ", 20)
        check(True, "PgUp scrolled the shell-side scrollback")
        b.key("pgdn", 1.0)
        # Crash the terminal guest itself: containment
        # closes it, the built-in terminal takes over, and
        # the shell keeps working.
        b.send("appisol crash terminal")
        b.wait_for("terminal: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Terminal' crashed", 20)
        check(True, "terminal guest crash contained")
        out = b.cmd_output("echo INSHELL_OK")
        check("INSHELL_OK" in out,
              "shell works on the built-in terminal after "
              "the crash: %r" % out[:120])
        # Leave to the browser and exit it: returning to
        # the terminal restarts the guest.
        b.key("f4", 1.0)
        b.wait_for("browser: isolated app started", 20)
        b.key("esc", 1.0)
        b.wait_for("terminal: isolated app started", 20)
        check(True, "terminal guest restarted on return")
        out = b.cmd_output("echo GUEST_BACK")
        check("GUEST_BACK" in out,
              "shell works through the restarted guest: %r"
              % out[:120])

        # 25. Installer (isolated): the guest renders the
        #    shell-side snapshot; steps and all judgments
        #    stay shell-side. This boot has no disk, so
        #    the diskless path runs (the full install flow
        #    through the isolated installer is covered by
        #    installer-test). Crashing the suspended
        #    installer guest is contained, and reopening
        #    restarts the guest.
        b.key("ctrl-i", 1.0)
        b.wait_for("guisess: session started for "
                   "app-installer.elf", 20)
        b.wait_for("installer: isolated app started", 20)
        check(True, "installer session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("56-installer.ppm")
        inst_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                                cx0 + 900, cy0 + 400)
        check(inst_n > 200,
              "installer welcome renders in the guest "
              "(%d px)" % inst_n)
        b.key("ret", 1.0)
        b.wait_for("installer: step disk", 20)
        check(True, "Enter advanced through the shell-side "
              "dispatch")
        time.sleep(1.0)
        w, h, raw = b.screendump("57-installer-disk.ppm")
        inst_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                                cx0 + 900, cy0 + 400)
        check(inst_n > 200,
              "installer disk step renders in the guest "
              "(%d px)" % inst_n)
        # Esc leaves to the terminal: the desktop's
        # global Esc handling preempts the installer's
        # own step-back (pre-existing in-shell behavior,
        # measured on the pre-batch tree; mirrored
        # unchanged). The installer session stays alive
        # (suspended) and the shell works.
        b.key("esc", 1.0)
        out = b.cmd_output("echo INST_BACK")
        check("INST_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended installer guest from the
        # shell: containment closes only that session.
        b.send("appisol crash installer")
        b.wait_for("installer: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Installer' crashed", 20)
        check(True, "installer guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the installer crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        b.key("ctrl-i", 1.0)
        b.wait_for("installer: isolated app started", 20)
        check(True, "installer guest restarted on reopen")
        # Esc at the welcome step exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 26. Policy Editor (isolated): the guest renders
        #    the shell-side snapshot; values, saves and
        #    permission checks stay shell-side. Opening is
        #    admin-only (this boot logs in as admin).
        b.key("ctrl-y", 1.0)
        b.wait_for("guisess: session started for "
                   "app-policy.elf", 20)
        b.wait_for("policy: isolated app started", 20)
        check(True, "policy session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("58-policy.ppm")
        pol_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                               cx0 + 900, cy0 + 400)
        check(pol_n > 200,
              "policy editor renders in the guest "
              "(%d px)" % pol_n)
        # Move to the guest_login row (row 4) and toggle
        # it off, then save with S.
        for _ in range(4):
            b.key("down", 0.3)
        b.key("right", 0.5)
        b.key("s", 0.5)
        b.wait_for("policy: saved", 20)
        check(True, "policy save reported")
        # Esc leaves to the terminal (global Esc handling
        # preempts the editor's own exit, as with the
        # installer). Verify the value in settings.txt
        # from the shell, then restore it.
        b.key("esc", 1.0)
        out = b.cmd_output("cat settings.txt")
        check("guest_login=off" in out,
              "guest_login=off saved to settings.txt: "
              "%r" % out[:200])
        # Reopening resumes the suspended session (no
        # fresh start log), so prove it is back by its
        # rendering, then toggle the value back on.
        b.key("ctrl-y", 1.0)
        time.sleep(1.0)
        w, h, raw = b.screendump("59-policy-reopen.ppm")
        pol_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                               cx0 + 900, cy0 + 400)
        check(pol_n > 200,
              "policy editor renders again on reopen "
              "(%d px)" % pol_n)
        for _ in range(4):
            b.key("down", 0.3)
        b.key("right", 0.5)
        b.key("s", 0.5)
        b.wait_for("policy: saved", 20)
        b.key("esc", 1.0)
        out = b.cmd_output("cat settings.txt")
        check("guest_login=on" in out,
              "guest_login restored to on: %r" % out[:200])
        # Crash the suspended policy guest from the
        # shell: containment closes only that session.
        b.send("appisol crash policy")
        b.wait_for("policy: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Policy Editor' crashed", 20)
        check(True, "policy guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the policy crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        b.key("ctrl-y", 1.0)
        b.wait_for("policy: isolated app started", 20)
        check(True, "policy guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 27. Task Manager (isolated): the guest renders
        #    the shell-side session ledger and measured
        #    memory; ending sessions from the guest is
        #    verified by taskmgr-test. Here: rendering,
        #    crash containment and restart on reopen.
        b.key("ctrl-s", 1.0)
        b.wait_for("guisess: session started for "
                   "app-taskmgr.elf", 20)
        b.wait_for("taskmgr: isolated app started", 20)
        check(True, "taskmgr session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("60-taskmgr.ppm")
        tm_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 400)
        check(tm_n > 200,
              "task manager renders in the guest "
              "(%d px)" % tm_n)
        # Esc leaves to the terminal (global Esc handling,
        # as with the other delegated apps).
        b.key("esc", 1.0)
        out = b.cmd_output("echo TM_BACK")
        check("TM_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended taskmgr guest from the
        # shell: containment closes only that session.
        b.send("appisol crash taskmgr")
        b.wait_for("taskmgr: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Task Manager' crashed", 20)
        check(True, "taskmgr guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the taskmgr crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        b.key("ctrl-s", 1.0)
        b.wait_for("taskmgr: isolated app started", 20)
        check(True, "taskmgr guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 28. Audit Log Viewer (isolated): the guest
        #    renders the shell-side audit log and the
        #    hash-chain verification result; scrolling
        #    and re-verifying are verified by
        #    auditviewer-test. Here: rendering, crash
        #    containment and restart on reopen.
        b.key("ctrl-x", 1.0)
        b.wait_for("guisess: session started for "
                   "app-auditview.elf", 20)
        b.wait_for("auditviewer: isolated app started", 20)
        check(True, "auditviewer session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("61-auditviewer.ppm")
        av_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 400)
        check(av_n > 200,
              "audit log viewer renders in the guest "
              "(%d px)" % av_n)
        # Esc leaves to the terminal (global Esc handling,
        # as with the other delegated apps).
        b.key("esc", 1.0)
        out = b.cmd_output("echo AV_BACK")
        check("AV_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended auditviewer guest from the
        # shell: containment closes only that session.
        b.send("appisol crash auditviewer")
        b.wait_for("auditviewer: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Audit Log Viewer' crashed",
                   20)
        check(True, "auditviewer guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the auditviewer crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        b.key("ctrl-x", 1.0)
        b.wait_for("auditviewer: isolated app started", 20)
        check(True, "auditviewer guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 29. Disk Management (isolated): the guest
        #    renders the shell-side disk state; the real
        #    measurements and sync are verified by
        #    diskmgmt-test. Here: rendering, crash
        #    containment and restart on reopen. No
        #    default shortcut key, so open it from the
        #    launcher (tile 28: Down x4 + Right x3).
        def open_diskmgmt():
            open_launcher(b)
            for _ in range(4):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Disk Management", 20)
            b.wait_for("diskmgmt: opened, ", 20)

        open_diskmgmt()
        check(True, "diskmgmt session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("62-diskmgmt.ppm")
        dm_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(dm_n > 200,
              "disk management renders in the guest "
              "(%d px)" % dm_n)
        # Esc leaves to the terminal (global Esc handling,
        # as with the other delegated apps).
        b.key("esc", 1.0)
        out = b.cmd_output("echo DM_BACK")
        check("DM_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended diskmgmt guest from the
        # shell: containment closes only that session.
        b.send("appisol crash diskmgmt")
        b.wait_for("diskmgmt: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Disk Management' crashed",
                   20)
        check(True, "diskmgmt guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the diskmgmt crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        open_diskmgmt()
        check(True, "diskmgmt guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 30. Device Manager (isolated): the guest
        #    renders the shell-side device enumeration;
        #    the real enumeration is verified by
        #    devmgr-test. Here: rendering, crash
        #    containment and restart on reopen. No
        #    default shortcut key, so open it from the
        #    launcher (tile 29: Down x4 + Right x4).
        def open_devmgr():
            open_launcher(b)
            for _ in range(4):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Device Manager", 20)
            b.wait_for("devmgr: opened, ", 20)

        open_devmgr()
        check(True, "devmgr session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("63-devmgr.ppm")
        dv_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(dv_n > 200,
              "device manager renders in the guest "
              "(%d px)" % dv_n)
        # Esc leaves to the terminal (global Esc handling,
        # as with the other delegated apps).
        b.key("esc", 1.0)
        out = b.cmd_output("echo DV_BACK")
        check("DV_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended devmgr guest from the
        # shell: containment closes only that session.
        b.send("appisol crash devmgr")
        b.wait_for("devmgr: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Device Manager' crashed",
                   20)
        check(True, "devmgr guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the devmgr crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        open_devmgr()
        check(True, "devmgr guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 31. Performance Monitor (isolated): the guest
        #    renders the shell-side measured values and
        #    its history graph; the real values are
        #    verified by perfmon-test. Here: rendering,
        #    crash containment and restart on reopen.
        #    No default shortcut key, so open it from
        #    the launcher (tile 30: Down x4 + Right x5).
        def open_perfmon():
            open_launcher(b)
            for _ in range(4):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Performance Monitor", 20)
            b.wait_for("perfmon: opened, ", 20)

        open_perfmon()
        check(True, "perfmon session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("64-perfmon.ppm")
        pm_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(pm_n > 200,
              "performance monitor renders in the guest "
              "(%d px)" % pm_n)
        # Esc leaves to the terminal (global Esc handling,
        # as with the other delegated apps).
        b.key("esc", 1.0)
        out = b.cmd_output("echo PM_BACK")
        check("PM_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended perfmon guest from the
        # shell: containment closes only that session.
        b.send("appisol crash perfmon")
        b.wait_for("perfmon: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Performance Monitor' "
                   "crashed",
                   20)
        check(True, "perfmon guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the perfmon crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        open_perfmon()
        check(True, "perfmon guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 32. Prism Security (isolated): the guest renders
        #    the shell-side rule-based scan; the real
        #    detection is verified by security-app-test.
        #    Here: rendering, crash containment and
        #    restart on reopen. No default shortcut key,
        #    so open it from the launcher (tile 31:
        #    Down x5).
        def open_prismsec():
            open_launcher(b)
            for _ in range(5):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Prism Security", 20)
            b.wait_for("prismsec: opened, findings ", 20)

        open_prismsec()
        check(True, "prismsec session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("65-prismsec.ppm")
        ps_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(ps_n > 200,
              "prism security renders in the guest "
              "(%d px)" % ps_n)
        # Esc leaves to the terminal (global Esc handling,
        # as with the other delegated apps).
        b.key("esc", 1.0)
        out = b.cmd_output("echo PS_BACK")
        check("PS_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        # Crash the suspended prismsec guest from the
        # shell: containment closes only that session.
        b.send("appisol crash prismsecurity")
        b.wait_for("prismsec: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Prism Security' "
                   "crashed",
                   20)
        check(True, "prismsec guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the prismsec crash: %r"
              % out[:120])
        # Reopening restarts the guest.
        open_prismsec()
        check(True, "prismsec guest restarted on reopen")
        # Esc exits to the terminal.
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 33. Calculator (isolated): the guest evaluates
        #    fixed-point expressions itself; the real
        #    arithmetic is verified by calculator-test
        #    and test_calc. Here: rendering, crash
        #    containment and restart on reopen. No
        #    default shortcut key, so open it from the
        #    launcher (tile 32: Down x5 + Right).
        def open_calculator():
            open_launcher(b)
            for _ in range(5):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Calculator", 20)
            b.wait_for("calculator: opened", 20)

        open_calculator()
        check(True, "calculator session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("66-calculator.ppm")
        calc_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                                cx0 + 900, cy0 + 430)
        check(calc_n > 200,
              "calculator renders in the guest "
              "(%d px)" % calc_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CALC_BACK")
        check("CALC_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash calculator")
        b.wait_for("calculator: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Calculator' "
                   "crashed",
                   20)
        check(True, "calculator guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the calculator crash: %r"
              % out[:120])
        open_calculator()
        check(True, "calculator guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 34. Backup (isolated, delegated): the guest
        #    renders the shell-side archive list; the
        #    real create/restore/delete cycle is
        #    verified by backup-test. Here: rendering,
        #    crash containment and restart on reopen.
        #    No default shortcut key, so open it from
        #    the launcher (tile 33: Down x5 + Right x2).
        def open_backup():
            open_launcher(b)
            for _ in range(5):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Backup", 20)
            b.wait_for("backup: opened", 20)

        open_backup()
        check(True, "backup session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("67-backup.ppm")
        bk_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(bk_n > 200,
              "backup renders in the guest (%d px)" % bk_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo BK_BACK")
        check("BK_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash backup")
        b.wait_for("backup: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Backup' "
                   "crashed",
                   20)
        check(True, "backup guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the backup crash: %r"
              % out[:120])
        open_backup()
        check(True, "backup guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 35. Prism-V (isolated, delegated): the guest
        #    renders the shell-side VM list; the real
        #    guest boot cycle is verified by prismv-test.
        #    Here: rendering, crash containment and
        #    restart on reopen. No default shortcut key,
        #    so open it from the launcher (tile 34:
        #    Down x5 + Right x3).
        def open_prismv():
            open_launcher(b)
            for _ in range(5):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Prism-V", 20)
            b.wait_for("prismv: opened", 20)

        open_prismv()
        check(True, "prismv session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("68-prismv.ppm")
        pv_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(pv_n > 200,
              "prismv renders in the guest (%d px)" % pv_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PV_BACK")
        check("PV_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash prismv")
        b.wait_for("prismv: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Prism-V' "
                   "crashed",
                   20)
        check(True, "prismv guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the prismv crash: %r"
              % out[:120])
        open_prismv()
        check(True, "prismv guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 36. Archive Manager (isolated, delegated): the
        #    guest renders the shell-side ZIP list; the
        #    real create/list/preview/extract cycle is
        #    verified by archive-test. Here: rendering,
        #    crash containment and restart on reopen.
        #    No default shortcut key, so open it from
        #    the launcher (tile 35: Down x5 + Right x4).
        def open_archive():
            open_launcher(b)
            for _ in range(5):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Archive Manager", 20)
            b.wait_for("archive: opened", 20)

        open_archive()
        check(True, "archive session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("69-archive.ppm")
        ar_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(ar_n > 200,
              "archive renders in the guest (%d px)" % ar_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo AR_BACK")
        check("AR_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash archive")
        b.wait_for("archive: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Archive Manager' "
                   "crashed",
                   20)
        check(True, "archive guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the archive crash: %r"
              % out[:120])
        open_archive()
        check(True, "archive guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 37. ToDo (isolated, pure logic): the guest
        #    renders the task list from todo.txt; the real
        #    add/filter/done/reboot cycle is verified by
        #    todo-test. Here: rendering, crash containment
        #    and restart on reopen. No default shortcut
        #    key, so open it from the launcher (tile 36:
        #    Down x5 + Right x5).
        def open_todo():
            open_launcher(b)
            for _ in range(5):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: ToDo", 20)
            b.wait_for("todo: opened", 20)

        open_todo()
        check(True, "todo session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("70-todo.ppm")
        td_n = count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(td_n > 200,
              "todo renders in the guest (%d px)" % td_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TD_BACK")
        check("TD_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash todo")
        b.wait_for("todo: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'ToDo' "
                   "crashed",
                   20)
        check(True, "todo guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the todo crash: %r"
              % out[:120])
        open_todo()
        check(True, "todo guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 38. Time Tracker (isolated, pure logic): the
        #     guest renders history/totals from
        #     timetracker.txt; the real start/elapsed/
        #     stop/reboot cycle is verified by
        #     timetracker-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from the
        #     launcher (tile 37: Down x6).
        def open_timetracker():
            open_launcher(b)
            for _ in range(6):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Time Tracker", 20)
            b.wait_for("timetracker: opened", 20)

        open_timetracker()
        check(True, "timetracker session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("71-timetracker.ppm")
        # This app draws mostly in dim/accent colours, so
        # count bright-enough pixels, not near-white only.
        tt_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    tt_n += 1
        check(tt_n > 200,
              "timetracker renders in the guest (%d px)"
              % tt_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TT_BACK")
        check("TT_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash timetracker")
        b.wait_for("timetracker: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Time Tracker' "
                   "crashed",
                   20)
        check(True, "timetracker guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the timetracker crash: %r"
              % out[:120])
        open_timetracker()
        check(True, "timetracker guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 39. Gantt Chart (isolated, pure logic): the
        #     guest renders the bar chart from
        #     gantt.txt; the real add/edit/delete/reboot
        #     cycle is verified by gantt-test. Here:
        #     rendering, crash containment and restart
        #     on reopen. No default shortcut key, so
        #     open it from the launcher (tile 38:
        #     Down x6 + Right).
        def open_gantt():
            open_launcher(b)
            for _ in range(6):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Gantt Chart", 20)
            b.wait_for("gantt: opened", 20)

        open_gantt()
        check(True, "gantt session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("72-gantt.ppm")
        # This app draws mostly in dim/accent colours, so
        # count bright-enough pixels, not near-white only.
        gt_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    gt_n += 1
        check(gt_n > 200,
              "gantt renders in the guest (%d px)"
              % gt_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo GT_BACK")
        check("GT_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash gantt")
        b.wait_for("gantt: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Gantt Chart' "
                   "crashed",
                   20)
        check(True, "gantt guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the gantt crash: %r"
              % out[:120])
        open_gantt()
        check(True, "gantt guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 40. Mind Map (isolated, pure logic): the
        #     guest renders the node tree from
        #     mindmap.txt; the real add/fold/delete/
        #     reboot cycle is verified by
        #     mindmap-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 39: Down x6 + Right
        #     x2).
        def open_mindmap():
            open_launcher(b)
            for _ in range(6):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Mind Map", 20)
            b.wait_for("mindmap: opened", 20)

        open_mindmap()
        check(True, "mindmap session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("73-mindmap.ppm")
        # This app draws mostly in dim/accent colours, so
        # count bright-enough pixels, not near-white only.
        mm_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    mm_n += 1
        check(mm_n > 200,
              "mindmap renders in the guest (%d px)"
              % mm_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo MM_BACK")
        check("MM_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash mindmap")
        b.wait_for("mindmap: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Mind Map' "
                   "crashed",
                   20)
        check(True, "mindmap guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the mindmap crash: %r"
              % out[:120])
        open_mindmap()
        check(True, "mindmap guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 41. Diagram (isolated, pure logic): the
        #     guest renders the shapes and links from
        #     diagram.txt; the real add/link/move/
        #     delete/reboot cycle is verified by
        #     diagram-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 40: Down x6 + Right
        #     x3).
        def open_diagram():
            open_launcher(b)
            for _ in range(6):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Diagram", 20)
            b.wait_for("diagram: opened", 20)

        open_diagram()
        check(True, "diagram session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("74-diagram.ppm")
        # This app draws mostly in dim/accent colours, so
        # count bright-enough pixels, not near-white only.
        dg_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    dg_n += 1
        check(dg_n > 200,
              "diagram renders in the guest (%d px)"
              % dg_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DG_BACK")
        check("DG_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash diagram")
        b.wait_for("diagram: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Diagram' "
                   "crashed",
                   20)
        check(True, "diagram guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the diagram crash: %r"
              % out[:120])
        open_diagram()
        check(True, "diagram guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 42. Business Cards (isolated, pure logic):
        #     the guest renders the cards from
        #     bizcard.txt; the real add/search/edit/
        #     export/import/reboot cycle is verified by
        #     bizcard-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 41: Down x6 + Right
        #     x4).
        def open_bizcard():
            open_launcher(b)
            for _ in range(6):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Business Cards", 20)
            b.wait_for("bizcard: opened", 20)

        open_bizcard()
        check(True, "bizcard session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("75-bizcard.ppm")
        bc_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    bc_n += 1
        check(bc_n > 200,
              "bizcard renders in the guest (%d px)"
              % bc_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo BC_BACK")
        check("BC_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash bizcard")
        b.wait_for("bizcard: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Business Cards' "
                   "crashed",
                   20)
        check(True, "bizcard guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the bizcard crash: %r"
              % out[:120])
        open_bizcard()
        check(True, "bizcard guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 43. Invoicing (isolated, pure logic): the
        #     guest renders the invoices from
        #     invoice.txt; the real create/items/tax/
        #     export/reboot cycle is verified by
        #     invoice-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 42: Down x6 + Right
        #     x5).
        def open_invoice():
            open_launcher(b)
            for _ in range(6):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Invoicing", 20)
            b.wait_for("invoice: opened", 20)

        open_invoice()
        check(True, "invoice session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("76-invoice.ppm")
        iv_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    iv_n += 1
        check(iv_n > 200,
              "invoice renders in the guest (%d px)"
              % iv_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo IV_BACK")
        check("IV_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash invoice")
        b.wait_for("invoice: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Invoicing' "
                   "crashed",
                   20)
        check(True, "invoice guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the invoice crash: %r"
              % out[:120])
        open_invoice()
        check(True, "invoice guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 44. PDF Viewer (isolated, pure logic): the
        #     guest lists sample.pdf and renders it with
        #     the in-tree PDF parser; the real open/page/
        #     zoom/outline/text/note/reboot cycle is
        #     verified by pdfviewer-test. Here: rendering,
        #     crash containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 43: Down x7).
        def open_pdfview():
            open_launcher(b)
            for _ in range(7):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: PDF Viewer", 20)
            b.wait_for("pdfview: opened", 20)

        open_pdfview()
        check(True, "pdfview session started")
        b.wait_for("pdfview: listed 1", 20)
        b.key("ret", 1.0)
        b.wait_for("pdfview: opened sample.pdf pages=2", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("77-pdfview.ppm")
        pv_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    pv_n += 1
        check(pv_n > 200,
              "pdfview renders in the guest (%d px)"
              % pv_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PV_BACK")
        check("PV_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash pdfview")
        b.wait_for("pdfview: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'PDF Viewer' "
                   "crashed",
                   20)
        check(True, "pdfview guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the pdfview crash: %r"
              % out[:120])
        open_pdfview()
        check(True, "pdfview guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 45. PDF Editor (isolated, pure logic): the
        #     guest loads sample.pdf and lists its pages
        #     for editing; the real merge/rotate/stamp/
        #     split/write cycle is verified by
        #     pdfeditor-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from the
        #     launcher (tile 44: Down x7 + Right).
        def open_pdfedit():
            open_launcher(b)
            for _ in range(7):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: PDF Editor", 20)
            b.wait_for("pdfedit: opened", 20)

        open_pdfedit()
        check(True, "pdfedit session started")
        b.wait_for("pdfedit: listed 1", 20)
        b.key("ret", 1.0)
        b.wait_for("pdfedit: loaded sample.pdf pages=2", 20)
        b.wait_for("pdfedit: entries 2", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("78-pdfedit.ppm")
        pe_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    pe_n += 1
        check(pe_n > 200,
              "pdfedit renders in the guest (%d px)"
              % pe_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PE_BACK")
        check("PE_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash pdfedit")
        b.wait_for("pdfedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'PDF Editor' "
                   "crashed",
                   20)
        check(True, "pdfedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the pdfedit crash: %r"
              % out[:120])
        open_pdfedit()
        check(True, "pdfedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 46. Code Editor (isolated, pure logic): the
        #     guest lists text files, creates a new C
        #     file in a tab and renders it with syntax
        #     colours; the full edit/find/replace/save
        #     cycle is verified by codeeditor-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (tile 45: Down x7 + Right x2).
        def open_codeedit():
            open_launcher(b)
            for _ in range(7):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Code Editor", 20)
            b.wait_for("codeedit: opened", 20)

        open_codeedit()
        check(True, "codeedit session started")
        b.wait_for("codeedit: listed ", 20)
        b.key("n", 0.6)
        for _ch in "iso.c":
            b.key("dot" if _ch == "." else _ch, 0.25)
        b.key("ret", 0.8)
        b.wait_for("codeedit: new iso.c", 20)
        for _ch in "int iso;":
            b.key("spc" if _ch == " " else
                  "semicolon" if _ch == ";" else _ch,
                  0.25)
        time.sleep(1.0)
        w, h, raw = b.screendump("79-codeedit.ppm")
        ce_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    ce_n += 1
        check(ce_n > 200,
              "codeedit renders in the guest (%d px)"
              % ce_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CE_BACK")
        check("CE_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash codeedit")
        b.wait_for("codeedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Code Editor' "
                   "crashed",
                   20)
        check(True, "codeedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the codeedit crash: %r"
              % out[:120])
        open_codeedit()
        check(True, "codeedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 47. Regex Tester (isolated, pure logic):
        #     the guest opens with a sample pattern
        #     and text and renders the matches with
        #     highlights; the full pattern / replace /
        #     flag / error cycle is verified by
        #     regex-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 46: Down x7 +
        #     Right x3).
        def open_regex():
            open_launcher(b)
            for _ in range(7):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Regex Tester", 20)
            b.wait_for("regex: opened", 20)

        open_regex()
        check(True, "regex session started")
        b.wait_for("regex: matches 3", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("80-regex.ppm")
        rx_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    rx_n += 1
        check(rx_n > 200,
              "regex renders in the guest (%d px)"
              % rx_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo RX_BACK")
        check("RX_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash regex")
        b.wait_for("regex: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Regex Tester' "
                   "crashed",
                   20)
        check(True, "regex guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the regex crash: %r"
              % out[:120])
        open_regex()
        check(True, "regex guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 48. JSON/XML Viewer (isolated, pure logic):
        #     the guest opens with a JSON sample shown
        #     formatted; the full pretty / tree /
        #     minify / error / file cycle is verified
        #     by jsonxml-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 47: Down x7 +
        #     Right x4).
        def open_jsonxml():
            open_launcher(b)
            for _ in range(7):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: JSON/XML Viewer", 20)
            b.wait_for("jsonxml: opened", 20)

        open_jsonxml()
        check(True, "jsonxml session started")
        b.wait_for("jsonxml: ok json nodes 20", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("81-jsonxml.ppm")
        jx_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    jx_n += 1
        check(jx_n > 200,
              "jsonxml renders in the guest (%d px)"
              % jx_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo JX_BACK")
        check("JX_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash jsonxml")
        b.wait_for("jsonxml: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'JSON/XML Viewer' "
                   "crashed",
                   20)
        check(True, "jsonxml guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the jsonxml crash: %r"
              % out[:120])
        open_jsonxml()
        check(True, "jsonxml guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 49. Hex Editor (isolated, pure logic): the
        #     guest opens on the file picker; the full
        #     open / edit / search / save cycle is
        #     verified by hexeditor-test. Here:
        #     rendering, crash containment and restart
        #     on reopen. No default shortcut key, so
        #     open it from the launcher (tile 48:
        #     Down x7 + Right x5).
        def open_hexedit():
            open_launcher(b)
            for _ in range(7):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Hex Editor", 20)
            b.wait_for("hexedit: opened", 20)

        open_hexedit()
        check(True, "hexedit session started")
        b.wait_for("hexedit: listed ", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("82-hexedit.ppm")
        hx_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    hx_n += 1
        check(hx_n > 200,
              "hexedit renders in the guest (%d px)"
              % hx_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo HX_BACK")
        check("HX_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash hexedit")
        b.wait_for("hexedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Hex Editor' "
                   "crashed",
                   20)
        check(True, "hexedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the hexedit crash: %r"
              % out[:120])
        open_hexedit()
        check(True, "hexedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 50. Diff Viewer (isolated, pure logic): the
        #     guest opens with the sample diff shown;
        #     the full open / edit / jump / view cycle
        #     is verified by diffviewer-test. Here:
        #     rendering, crash containment and restart
        #     on reopen. No default shortcut key, so
        #     open it from the launcher (tile 49:
        #     Down x8).
        def open_diffview():
            open_launcher(b)
            for _ in range(8):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Diff Viewer", 20)
            b.wait_for("diffview: opened", 20)

        open_diffview()
        check(True, "diffview session started")
        b.wait_for("diffview: diff added=3 deleted=2 "
                   "changed=2 hunks=2", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("83-diffview.ppm")
        dv_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    dv_n += 1
        check(dv_n > 200,
              "diffview renders in the guest (%d px)"
              % dv_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DV_BACK")
        check("DV_BACK" in out,
              "Esc returned to the terminal, shell alive: "
              "%r" % out[:120])
        b.send("appisol crash diffview")
        b.wait_for("diffview: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Diff Viewer' "
                   "crashed",
                   20)
        check(True, "diffview guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the diffview crash: %r"
              % out[:120])
        open_diffview()
        check(True, "diffview guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 51. Encoding Converter (isolated, pure
        #     logic): the guest opens with the sample
        #     text converted to Base64; the full
        #     conversion cycle is verified by
        #     encode-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from
        #     the launcher (tile 50: Down x8, Right).
        def open_encode():
            open_launcher(b)
            for _ in range(8):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Encoding Converter",
                       20)
            b.wait_for("encode: opened", 20)

        open_encode()
        check(True, "encode session started")
        b.wait_for("encode: converted mode=base64 "
                   "dir=0 in=73 out=100 replaced=0 "
                   "hash=07257fc5", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("84-encode.ppm")
        enc_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    enc_n += 1
        check(enc_n > 200,
              "encode renders in the guest (%d px)"
              % enc_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo ENC_BACK")
        check("ENC_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash encode")
        b.wait_for("encode: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Encoding Converter' "
                   "crashed",
                   20)
        check(True, "encode guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the encode crash: %r"
              % out[:120])
        open_encode()
        check(True, "encode guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 52. API Client (isolated, shell-delegated
        #     sending): the guest opens with the
        #     sample URL; real HTTP/HTTPS round trips
        #     are verified by apiclient-test. Here:
        #     rendering, crash containment and restart
        #     on reopen. No default shortcut key, so
        #     open it from the launcher (tile 51:
        #     Down x8, Right x2).
        def open_apiclient():
            open_launcher(b)
            for _ in range(8):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: API Client", 20)
            b.wait_for("apiclient: opened", 20)

        open_apiclient()
        check(True, "apiclient session started")
        b.wait_for("apiclient: loaded history=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("85-apiclient.ppm")
        api_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    api_n += 1
        check(api_n > 200,
              "apiclient renders in the guest (%d px)"
              % api_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo API_BACK")
        check("API_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash apiclient")
        b.wait_for("apiclient: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'API Client' crashed",
                   20)
        check(True, "apiclient guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the apiclient crash: %r"
              % out[:120])
        open_apiclient()
        check(True, "apiclient guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 53. Database Browser (isolated, pure logic):
        #     the guest opens the built-in sample.db;
        #     table/schema/filter behaviour is verified
        #     by dbbrowser-test. Here: rendering, crash
        #     containment and restart on reopen. No
        #     default shortcut key, so open it from the
        #     launcher (tile 52: Down x8, Right x3).
        def open_dbbrowser():
            open_launcher(b)
            for _ in range(8):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Database Browser", 20)
            b.wait_for("dbbrowser: opened", 20)

        open_dbbrowser()
        check(True, "dbbrowser session started")
        b.wait_for("dbbrowser: opened sample.db", 20)
        b.wait_for("dbbrowser: table users rows=6", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("86-dbbrowser.ppm")
        db_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    db_n += 1
        check(db_n > 200,
              "dbbrowser renders in the guest (%d px)"
              % db_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DB_BACK")
        check("DB_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash dbbrowser")
        b.wait_for("dbbrowser: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Database Browser' "
                   "crashed", 20)
        check(True, "dbbrowser guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the dbbrowser crash: %r"
              % out[:120])
        open_dbbrowser()
        check(True, "dbbrowser guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 54. Git Client (isolated, pure logic): the
        #     guest opens the built-in sample-repo.zip;
        #     history/status/commit behaviour is
        #     verified by gitclient-test. Here:
        #     rendering, crash containment and restart
        #     on reopen. No default shortcut key, so
        #     open it from the launcher (tile 53:
        #     Down x8, Right x4).
        def open_gitclient():
            open_launcher(b)
            for _ in range(8):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Git Client", 20)
            b.wait_for("gitclient: opened", 20)

        open_gitclient()
        check(True, "gitclient session started")
        b.wait_for("gitclient: opened sample-repo.zip",
                   20)
        b.wait_for("gitclient: history commits=6", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("87-gitclient.ppm")
        git_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    git_n += 1
        check(git_n > 200,
              "gitclient renders in the guest (%d px)"
              % git_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo GIT_BACK")
        check("GIT_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash gitclient")
        b.wait_for("gitclient: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Git Client' "
                   "crashed", 20)
        check(True, "gitclient guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the gitclient crash: %r"
              % out[:120])
        open_gitclient()
        check(True, "gitclient guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 55. Packet Analyzer (isolated, pure logic):
        #     the guest opens the built-in sample.pcap;
        #     list/filter/statistics behaviour is
        #     verified by pcapview-test. Here:
        #     rendering, crash containment and restart
        #     on reopen. No default shortcut key, so
        #     open it from the launcher (tile 54:
        #     Down x8, Right x5).
        def open_pcapview():
            open_launcher(b)
            for _ in range(8):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Packet Analyzer", 20)
            b.wait_for("pcapview: opened", 20)

        open_pcapview()
        check(True, "pcapview session started")
        b.wait_for("pcapview: opened sample.pcap "
                   "packets=16", 20)
        b.wait_for("pcapview: selected #1 ARP", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("88-pcapview.ppm")
        pcap_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    pcap_n += 1
        check(pcap_n > 200,
              "pcapview renders in the guest (%d px)"
              % pcap_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PCAP_BACK")
        check("PCAP_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash pcapview")
        b.wait_for("pcapview: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Packet Analyzer' "
                   "crashed", 20)
        check(True, "pcapview guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the pcapview crash: %r"
              % out[:120])
        open_pcapview()
        check(True, "pcapview guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 56. Startup Manager (isolated, delegated):
        #     behaviour is verified by startup-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (Down x9, Right x0).
        def open_startup():
            open_launcher(b)
            for _ in range(9):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Startup Manager", 20)
            b.wait_for("startup: opened", 20)

        open_startup()
        check(True, "startup session started")
        b.wait_for("startup: listed apps=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("89-startup.ppm")
        startup_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    startup_n += 1
        check(startup_n > 200,
              "startup renders in the guest (%d px)"
              % startup_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo STARTUP_BACK")
        check("STARTUP_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash startup")
        b.wait_for("startup: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Startup Manager' "
                   "crashed", 20)
        check(True, "startup guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the startup crash: %r"
              % out[:120])
        open_startup()
        check(True, "startup guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 57. Uninstaller (isolated, delegated):
        #     behaviour is verified by uninstaller-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (Down x9, Right x1).
        def open_uninstaller():
            open_launcher(b)
            for _ in range(9):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Uninstaller", 20)
            b.wait_for("uninstaller: opened", 20)

        open_uninstaller()
        check(True, "uninstaller session started")
        b.wait_for("uninstaller: listed store=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("90-uninstaller.ppm")
        uninstaller_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    uninstaller_n += 1
        check(uninstaller_n > 200,
              "uninstaller renders in the guest (%d px)"
              % uninstaller_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo UNINSTALLER_BACK")
        check("UNINSTALLER_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash uninstaller")
        b.wait_for("uninstaller: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Uninstaller' "
                   "crashed", 20)
        check(True, "uninstaller guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the uninstaller crash: %r"
              % out[:120])
        open_uninstaller()
        check(True, "uninstaller guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 58. Disk Usage (isolated, delegated):
        #     behaviour is verified by diskusage-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (Down x9, Right x2).
        def open_diskusage():
            open_launcher(b)
            for _ in range(9):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Disk Usage", 20)
            b.wait_for("diskusage: opened", 20)

        open_diskusage()
        check(True, "diskusage session started")
        b.wait_for("diskusage: files=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("91-diskusage.ppm")
        diskusage_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    diskusage_n += 1
        check(diskusage_n > 200,
              "diskusage renders in the guest (%d px)"
              % diskusage_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DISKUSAGE_BACK")
        check("DISKUSAGE_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash diskusage")
        b.wait_for("diskusage: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Disk Usage' "
                   "crashed", 20)
        check(True, "diskusage guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the diskusage crash: %r"
              % out[:120])
        open_diskusage()
        check(True, "diskusage guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 59. File Search (isolated, delegated):
        #     behaviour is verified by filesearch-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (Down x9, Right x3).
        def open_filesearch():
            open_launcher(b)
            for _ in range(9):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: File Search", 20)
            b.wait_for("filesearch: opened", 20)

        open_filesearch()
        check(True, "filesearch session started")
        b.wait_for("filesearch: scanned=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("91-filesearch.ppm")
        filesearch_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    filesearch_n += 1
        check(filesearch_n > 200,
              "filesearch renders in the guest (%d px)"
              % filesearch_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FILESEARCH_BACK")
        check("FILESEARCH_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash filesearch")
        b.wait_for("filesearch: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'File Search' "
                   "crashed", 20)
        check(True, "filesearch guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the filesearch crash: %r"
              % out[:120])
        open_filesearch()
        check(True, "filesearch guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 60. Duplicate Finder (isolated, delegated):
        #     behaviour is verified by dupfinder-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (Down x9, Right x4).
        def open_dupfinder():
            open_launcher(b)
            for _ in range(9):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Duplicate Finder", 20)
            b.wait_for("dupfinder: opened", 20)

        open_dupfinder()
        check(True, "dupfinder session started")
        b.wait_for("dupfinder: scanned=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("92-dupfinder.ppm")
        dupfinder_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    dupfinder_n += 1
        check(dupfinder_n > 200,
              "dupfinder renders in the guest (%d px)"
              % dupfinder_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DUPFINDER_BACK")
        check("DUPFINDER_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash dupfinder")
        b.wait_for("dupfinder: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Duplicate Finder' "
                   "crashed", 20)
        check(True, "dupfinder guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the dupfinder crash: %r"
              % out[:120])
        open_dupfinder()
        check(True, "dupfinder guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 61. File Shredder (isolated, delegated):
        #     behaviour is verified by shredder-test.
        #     Here: rendering, crash containment and
        #     restart on reopen. No default shortcut
        #     key, so open it from the launcher
        #     (Down x9, Right x5).
        def open_shredder():
            open_launcher(b)
            for _ in range(9):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: File Shredder", 20)
            b.wait_for("shredder: opened", 20)

        open_shredder()
        check(True, "shredder session started")
        b.wait_for("shredder: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("93-shredder.ppm")
        shredder_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    shredder_n += 1
        check(shredder_n > 200,
              "shredder renders in the guest (%d px)"
              % shredder_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SHREDDER_BACK")
        check("SHREDDER_BACK" in out,
              "Esc returned to the terminal, shell "
              "alive: %r" % out[:120])
        b.send("appisol crash shredder")
        b.wait_for("shredder: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'File Shredder' "
                   "crashed", 20)
        check(True, "shredder guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the shredder crash: %r"
              % out[:120])
        open_shredder()
        check(True, "shredder guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 62. System Information (isolated, delegated):
        #     behaviour is verified by sysinfo-test.
        def open_sysinfo():
            open_launcher(b)
            for _ in range(10):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: System Information", 20)
            b.wait_for("sysinfo: opened", 20)

        open_sysinfo()
        check(True, "sysinfo session started")
        b.wait_for("sysinfo: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("94-sysinfo.ppm")
        sysinfo_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    sysinfo_n += 1
        check(sysinfo_n > 200,
              "sysinfo renders in the guest (%d px)" % sysinfo_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SYSINFO_BACK")
        check("SYSINFO_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash sysinfo")
        b.wait_for("sysinfo: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'System Information' "
                   "crashed", 20)
        check(True, "sysinfo guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the sysinfo crash: %r" % out[:120])
        open_sysinfo()
        check(True, "sysinfo guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 63. Font Manager (isolated, delegated):
        #     behaviour is verified by fontmgr-test.
        def open_fontmgr():
            open_launcher(b)
            for _ in range(10):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Font Manager", 20)
            b.wait_for("fontmgr: opened", 20)

        open_fontmgr()
        check(True, "fontmgr session started")
        b.wait_for("fontmgr: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("95-fontmgr.ppm")
        fontmgr_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    fontmgr_n += 1
        check(fontmgr_n > 200,
              "fontmgr renders in the guest (%d px)" % fontmgr_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FONTMGR_BACK")
        check("FONTMGR_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash fontmgr")
        b.wait_for("fontmgr: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Font Manager' "
                   "crashed", 20)
        check(True, "fontmgr guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the fontmgr crash: %r" % out[:120])
        open_fontmgr()
        check(True, "fontmgr guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 64. Task Scheduler (isolated, delegated):
        #     behaviour is verified by scheduler-test.
        def open_scheduler():
            open_launcher(b)
            for _ in range(10):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Task Scheduler", 20)
            b.wait_for("scheduler: opened", 20)

        open_scheduler()
        check(True, "scheduler session started")
        b.wait_for("scheduler: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("96-scheduler.ppm")
        scheduler_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    scheduler_n += 1
        check(scheduler_n > 200,
              "scheduler renders in the guest (%d px)" % scheduler_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SCHEDULER_BACK")
        check("SCHEDULER_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash scheduler")
        b.wait_for("scheduler: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Task Scheduler' "
                   "crashed", 20)
        check(True, "scheduler guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the scheduler crash: %r" % out[:120])
        open_scheduler()
        check(True, "scheduler guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 65. Clipboard History (isolated, delegated):
        #     behaviour is verified by cliphist-test.
        def open_cliphist():
            open_launcher(b)
            for _ in range(10):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Clipboard History", 20)
            b.wait_for("cliphist: opened", 20)

        open_cliphist()
        check(True, "cliphist session started")
        b.wait_for("cliphist: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("97-cliphist.ppm")
        cliphist_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    cliphist_n += 1
        check(cliphist_n > 200,
              "cliphist renders in the guest (%d px)" % cliphist_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CLIPHIST_BACK")
        check("CLIPHIST_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash cliphist")
        b.wait_for("cliphist: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Clipboard History' "
                   "crashed", 20)
        check(True, "cliphist guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the cliphist crash: %r" % out[:120])
        open_cliphist()
        check(True, "cliphist guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 66. Password Manager (isolated, delegated):
        #     behaviour is verified by vault-test.
        def open_vault():
            open_launcher(b)
            for _ in range(10):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Password Manager", 20)
            b.wait_for("vault: opened", 20)

        open_vault()
        check(True, "vault session started")
        b.wait_for("vault: state=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("98-vault.ppm")
        vault_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    vault_n += 1
        check(vault_n > 200,
              "vault renders in the guest (%d px)" % vault_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo VAULT_BACK")
        check("VAULT_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash vault")
        b.wait_for("vault: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Password Manager' "
                   "crashed", 20)
        check(True, "vault guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the vault crash: %r" % out[:120])
        open_vault()
        check(True, "vault guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 67. Password Generator (isolated, delegated):
        #     behaviour is verified by pwgen-test.
        def open_pwgen():
            open_launcher(b)
            for _ in range(10):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Password Generator", 20)
            b.wait_for("pwgen: opened", 20)

        open_pwgen()
        check(True, "pwgen session started")
        b.wait_for("pwgen: len=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("99-pwgen.ppm")
        pwgen_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    pwgen_n += 1
        check(pwgen_n > 200,
              "pwgen renders in the guest (%d px)" % pwgen_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PWGEN_BACK")
        check("PWGEN_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash pwgen")
        b.wait_for("pwgen: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Password Generator' "
                   "crashed", 20)
        check(True, "pwgen guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the vault crash: %r" % out[:120])
        open_pwgen()
        check(True, "pwgen guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 68. File Encryption (isolated, delegated):
        #     behaviour is verified by filecrypt-test.
        def open_filecrypt():
            open_launcher(b)
            for _ in range(11):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: File Encryption", 20)
            b.wait_for("filecrypt: opened", 20)

        open_filecrypt()
        check(True, "filecrypt session started")
        b.wait_for("filecrypt: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("100-filecrypt.ppm")
        filecrypt_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    filecrypt_n += 1
        check(filecrypt_n > 200,
              "filecrypt renders in the guest (%d px)" % filecrypt_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FILECRYPT_BACK")
        check("FILECRYPT_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash filecrypt")
        b.wait_for("filecrypt: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'File Encryption' "
                   "crashed", 20)
        check(True, "filecrypt guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the vault crash: %r" % out[:120])
        open_filecrypt()
        check(True, "filecrypt guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 69. Authenticator (isolated, delegated):
        #     behaviour is verified by totpapp-test.
        def open_totpapp():
            open_launcher(b)
            for _ in range(11):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Authenticator", 20)
            b.wait_for("totpapp: opened", 20)

        open_totpapp()
        check(True, "totpapp session started")
        b.wait_for("totpapp: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("101-totpapp.ppm")
        totpapp_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    totpapp_n += 1
        check(totpapp_n > 200,
              "totpapp renders in the guest (%d px)" % totpapp_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TOTPAPP_BACK")
        check("TOTPAPP_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash totpapp")
        b.wait_for("totpapp: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Authenticator' "
                   "crashed", 20)
        check(True, "totpapp guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the totpapp crash: %r"
              % out[:120])
        open_totpapp()
        check(True, "totpapp guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 70. Certificate Manager (isolated, delegated):
        #     behaviour is verified by certmgr-test.
        def open_certmgr():
            open_launcher(b)
            for _ in range(11):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Certificate Manager", 20)
            b.wait_for("certmgr: opened", 20)

        open_certmgr()
        check(True, "certmgr session started")
        b.wait_for("certmgr: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("102-certmgr.ppm")
        certmgr_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    certmgr_n += 1
        check(certmgr_n > 200,
              "certmgr renders in the guest (%d px)" % certmgr_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CERTMGR_BACK")
        check("CERTMGR_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash certmgr")
        b.wait_for("certmgr: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Certificate Manager' "
                   "crashed", 20)
        check(True, "certmgr guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the certmgr crash: %r"
              % out[:120])
        open_certmgr()
        check(True, "certmgr guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 71. Firewall Manager (isolated, delegated,
        #     admin only): behaviour is verified by
        #     firewall-test.
        def open_firewall():
            open_launcher(b)
            for _ in range(11):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Firewall Manager", 20)
            b.wait_for("firewall: opened", 20)

        open_firewall()
        check(True, "firewall session started")
        b.wait_for("firewall: rules=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("103-firewall.ppm")
        firewall_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    firewall_n += 1
        check(firewall_n > 200,
              "firewall renders in the guest (%d px)"
              % firewall_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FIREWALL_BACK")
        check("FIREWALL_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash firewall")
        b.wait_for("firewall: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Firewall Manager' "
                   "crashed", 20)
        check(True, "firewall guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the firewall crash: %r"
              % out[:120])
        open_firewall()
        check(True, "firewall guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 72. Security Check (isolated, delegated,
        #     admin only): behaviour is verified by
        #     seccheck-test.
        def open_seccheck():
            open_launcher(b)
            for _ in range(11):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Security Check", 20)
            b.wait_for("seccheck: opened", 20)

        open_seccheck()
        check(True, "seccheck session started")
        b.wait_for("seccheck: rows=16", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("104-seccheck.ppm")
        seccheck_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    seccheck_n += 1
        check(seccheck_n > 200,
              "seccheck renders in the guest (%d px)"
              % seccheck_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SECCHECK_BACK")
        check("SECCHECK_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash seccheck")
        b.wait_for("seccheck: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Security Check' "
                   "crashed", 20)
        check(True, "seccheck guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the seccheck crash: %r"
              % out[:120])
        open_seccheck()
        check(True, "seccheck guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 73. USB Key Manager (isolated, delegated,
        #     admin only): behaviour is verified by
        #     usbkey-test.
        def open_usbkey():
            open_launcher(b)
            for _ in range(11):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: USB Key Manager", 20)
            b.wait_for("usbkey: opened", 20)

        open_usbkey()
        check(True, "usbkey session started")
        b.wait_for("usbkey: keys=0", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("105-usbkey.ppm")
        usbkey_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    usbkey_n += 1
        check(usbkey_n > 200,
              "usbkey renders in the guest (%d px)"
              % usbkey_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo USBKEY_BACK")
        check("USBKEY_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash usbkey")
        b.wait_for("usbkey: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'USB Key Manager' "
                   "crashed", 20)
        check(True, "usbkey guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the usbkey crash: %r"
              % out[:120])
        open_usbkey()
        check(True, "usbkey guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 74. Audit Report (isolated, delegated,
        #     admin only): behaviour is verified by
        #     auditreport-test.
        def open_auditreport():
            open_launcher(b)
            for _ in range(12):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Audit Report", 20)
            b.wait_for("auditreport: opened", 20)

        open_auditreport()
        check(True, "auditreport session started")
        b.wait_for("auditreport: period=1", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("106-auditreport.ppm")
        auditreport_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    auditreport_n += 1
        check(auditreport_n > 200,
              "auditreport renders in the guest (%d px)"
              % auditreport_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo AUDITREPORT_BACK")
        check("AUDITREPORT_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash auditreport")
        b.wait_for("auditreport: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Audit Report' "
                   "crashed", 20)
        check(True, "auditreport guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the auditreport crash: %r"
              % out[:120])
        open_auditreport()
        check(True, "auditreport guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 75. Secret Notes (isolated, delegated; titles
        #     and bodies stay shell-side): behaviour is
        #     verified by secnotes-test.
        def open_secnotes():
            open_launcher(b)
            for _ in range(12):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Secret Notes", 20)
            b.wait_for("secnotes: opened", 20)

        open_secnotes()
        check(True, "secnotes session started")
        b.wait_for("secnotes: rows=", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("107-secnotes.ppm")
        secnotes_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    secnotes_n += 1
        check(secnotes_n > 200,
              "secnotes renders in the guest (%d px)"
              % secnotes_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SECNOTES_BACK")
        check("SECNOTES_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash secnotes")
        b.wait_for("secnotes: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Secret Notes' "
                   "crashed", 20)
        check(True, "secnotes guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the secnotes crash: %r"
              % out[:120])
        open_secnotes()
        check(True, "secnotes guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 76. Remote Desktop (isolated, delegated; the
        #     password stays shell-side): behaviour is
        #     verified by vnc-test.
        def open_vnc():
            open_launcher(b)
            for _ in range(12):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Remote Desktop", 20)
            b.wait_for("vnc: opened", 20)

        open_vnc()
        check(True, "vnc session started")
        b.wait_for("vnc: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("108-vnc.ppm")
        vnc_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    vnc_n += 1
        check(vnc_n > 200,
              "vnc renders in the guest (%d px)" % vnc_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo VNC_BACK")
        check("VNC_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash vnc")
        b.wait_for("vnc: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Remote Desktop' "
                   "crashed", 20)
        check(True, "vnc guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the vnc crash: %r"
              % out[:120])
        open_vnc()
        check(True, "vnc guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 77. FTP Client (isolated, delegated; the
        #     password stays shell-side): behaviour is
        #     verified by ftp-test.
        def open_ftp():
            open_launcher(b)
            for _ in range(12):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: FTP Client", 20)
            b.wait_for("ftp: opened", 20)

        open_ftp()
        check(True, "ftp session started")
        b.wait_for("ftp: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("109-ftp.ppm")
        ftp_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    ftp_n += 1
        check(ftp_n > 200,
              "ftp renders in the guest (%d px)" % ftp_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FTP_BACK")
        check("FTP_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash ftp")
        b.wait_for("ftp: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'FTP Client' "
                   "crashed", 20)
        check(True, "ftp guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the ftp crash: %r"
              % out[:120])
        open_ftp()
        check(True, "ftp guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 78. Network Speed Test (isolated, delegated):
        #     behaviour is verified by speed-test.
        def open_speed():
            open_launcher(b)
            for _ in range(12):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Network Speed Test", 20)
            b.wait_for("speed: opened", 20)

        open_speed()
        check(True, "speed session started")
        b.wait_for("speed: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("110-speed.ppm")
        speed_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    speed_n += 1
        check(speed_n > 200,
              "speed renders in the guest (%d px)" % speed_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SPEED_BACK")
        check("SPEED_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash speed")
        b.wait_for("speed: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Network Speed Test' "
                   "crashed", 20)
        check(True, "speed guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the speed crash: %r"
              % out[:120])
        open_speed()
        check(True, "speed guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 79. Port Scanner (isolated, delegated):
        #     behaviour is verified by portscan-test.
        def open_portscan():
            open_launcher(b)
            for _ in range(12):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Port Scanner", 20)
            b.wait_for("portscan: opened", 20)

        open_portscan()
        check(True, "portscan session started")
        b.wait_for("portscan: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("111-portscan.ppm")
        portscan_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    portscan_n += 1
        check(portscan_n > 200,
              "portscan renders in the guest (%d px)" % portscan_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PORTSCAN_BACK")
        check("PORTSCAN_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash portscan")
        b.wait_for("portscan: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Port Scanner' "
                   "crashed", 20)
        check(True, "portscan guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the portscan crash: %r"
              % out[:120])
        open_portscan()
        check(True, "portscan guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 80. DNS Lookup (isolated, delegated):
        #     behaviour is verified by dnslook-test.
        def open_dnslook():
            open_launcher(b)
            for _ in range(13):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: DNS Lookup", 20)
            b.wait_for("dnslook: opened", 20)

        open_dnslook()
        check(True, "dnslook session started")
        b.wait_for("dnslook: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("112-dnslook.ppm")
        dnslook_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    dnslook_n += 1
        check(dnslook_n > 200,
              "dnslook renders in the guest (%d px)" % dnslook_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DNSLOOK_BACK")
        check("DNSLOOK_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash dnslook")
        b.wait_for("dnslook: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'DNS Lookup' "
                   "crashed", 20)
        check(True, "dnslook guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the dnslook crash: %r"
              % out[:120])
        open_dnslook()
        check(True, "dnslook guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 81. Wake-on-LAN (isolated, delegated):
        #     behaviour is verified by wol-test.
        def open_wol():
            open_launcher(b)
            for _ in range(13):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Wake-on-LAN", 20)
            b.wait_for("wol: opened", 20)

        open_wol()
        check(True, "wol session started")
        b.wait_for("wol: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("113-wol.ppm")
        wol_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    wol_n += 1
        check(wol_n > 200,
              "wol renders in the guest (%d px)" % wol_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo WOL_BACK")
        check("WOL_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash wol")
        b.wait_for("wol: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Wake-on-LAN' "
                   "crashed", 20)
        check(True, "wol guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the wol crash: %r"
              % out[:120])
        open_wol()
        check(True, "wol guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 82. Shared Folder (isolated, delegated):
        #     behaviour is verified by share-test.
        def open_share():
            open_launcher(b)
            for _ in range(13):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Shared Folder", 20)
            b.wait_for("share: opened", 20)

        open_share()
        check(True, "share session started")
        b.wait_for("share: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("114-share.ppm")
        share_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    share_n += 1
        check(share_n > 200,
              "share renders in the guest (%d px)" % share_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SHARE_BACK")
        check("SHARE_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash share")
        b.wait_for("share: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Shared Folder' "
                   "crashed", 20)
        check(True, "share guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the share crash: %r"
              % out[:120])
        open_share()
        check(True, "share guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 83. Traffic Monitor (isolated, delegated):
        #     behaviour is verified by traffic-test.
        def open_traffic():
            open_launcher(b)
            for _ in range(13):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Traffic Monitor", 20)
            b.wait_for("traffic: opened", 20)

        open_traffic()
        check(True, "traffic session started")
        b.wait_for("traffic: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("115-traffic.ppm")
        traffic_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    traffic_n += 1
        check(traffic_n > 200,
              "traffic renders in the guest (%d px)" % traffic_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TRAFFIC_BACK")
        check("TRAFFIC_BACK" in out,
              "Esc returned to the terminal: %r" % out[:120])
        b.send("appisol crash traffic")
        b.wait_for("traffic: faulting now (on purpose)", 20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Traffic Monitor' "
                   "crashed", 20)
        check(True, "traffic guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the traffic crash: %r"
              % out[:120])
        open_traffic()
        check(True, "traffic guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 84. Download Manager (isolated, delegated):
        #     behaviour is verified by download-test.
        def open_download():
            open_launcher(b)
            for _ in range(13):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Download Manager", 20)
            b.wait_for("download: opened", 20)

        open_download()
        check(True, "download session started")
        b.wait_for("download: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("116-download.ppm")
        download_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    download_n += 1
        check(download_n > 200,
              "download renders in the guest (%d px)"
              % download_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DOWNLOAD_BACK")
        check("DOWNLOAD_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash download")
        b.wait_for("download: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Download Manager' "
                   "crashed", 20)
        check(True, "download guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the download crash: %r"
              % out[:120])
        open_download()
        check(True, "download guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 85. Connection List (isolated, delegated):
        #     behaviour is verified by connlist-test.
        def open_connlist():
            open_launcher(b)
            for _ in range(13):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Connection List", 20)
            b.wait_for("connlist: opened", 20)

        open_connlist()
        check(True, "connlist session started")
        b.wait_for("connlist: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("117-connlist.ppm")
        connlist_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    connlist_n += 1
        check(connlist_n > 200,
              "connlist renders in the guest (%d px)"
              % connlist_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CONNLIST_BACK")
        check("CONNLIST_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash connlist")
        b.wait_for("connlist: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Connection List' "
                   "crashed", 20)
        check(True, "connlist guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the connlist crash: %r"
              % out[:120])
        open_connlist()
        check(True, "connlist guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 86. Video Editor (isolated, pure logic):
        #     behaviour is verified by videdit-test.
        def open_videdit():
            open_launcher(b)
            for _ in range(14):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Video Editor", 20)
            b.wait_for("videdit: opened", 20)

        open_videdit()
        check(True, "videdit session started")
        b.wait_for("videdit: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("118-videdit.ppm")
        videdit_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    videdit_n += 1
        check(videdit_n > 200,
              "videdit renders in the guest (%d px)"
              % videdit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo VIDEDIT_BACK")
        check("VIDEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash videdit")
        b.wait_for("videdit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Video Editor' "
                   "crashed", 20)
        check(True, "videdit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the videdit crash: %r"
              % out[:120])
        open_videdit()
        check(True, "videdit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 87. Audio Editor (isolated, pure logic):
        #     behaviour is verified by audedit-test.
        def open_audedit():
            open_launcher(b)
            for _ in range(14):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Audio Editor", 20)
            b.wait_for("audedit: opened", 20)

        open_audedit()
        check(True, "audedit session started")
        b.wait_for("audedit: isolated app started", 20)
        time.sleep(1.0)
        w, h, raw = b.screendump("119-audedit.ppm")
        audedit_n = 0
        for _yy in range(cy0 + 8, min(h, cy0 + 430)):
            _base = _yy * w * 3
            for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                _i = _base + _xx * 3
                if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                    audedit_n += 1
        check(audedit_n > 200,
              "audedit renders in the guest (%d px)"
              % audedit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo AUDEDIT_BACK")
        check("AUDEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash audedit")
        b.wait_for("audedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Audio Editor' "
                   "crashed", 20)
        check(True, "audedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the audedit crash: %r"
              % out[:120])
        open_audedit()
        check(True, "audedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 88. Screen Recorder (isolated, delegated):
        #     behaviour is verified by screc-test.
        def open_screc():
            open_launcher(b)
            for _ in range(14):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Screen Recorder", 20)
            b.wait_for("screc: opened", 20)

        open_screc()
        check(True, "screc session started")
        b.wait_for("screc: isolated app started", 20)
        # The first composite can lag under load; retry the
        # dump (the brightness bar itself is unchanged).
        screc_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("120-screc.ppm")
            screc_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        screc_n += 1
            if screc_n > 200:
                break
            b.key("r", 0.5)
        check(screc_n > 200,
              "screc renders in the guest (%d px)"
              % screc_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SCREC_BACK")
        check("SCREC_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash screc")
        b.wait_for("screc: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Screen Recorder' "
                   "crashed", 20)
        check(True, "screc guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the screc crash: %r"
              % out[:120])
        open_screc()
        check(True, "screc guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 89. Screenshot Editor (isolated): behaviour is
        #     verified by shotedit-test.
        def open_shotedit():
            open_launcher(b)
            for _ in range(14):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Screenshot Editor", 20)
            b.wait_for("shotedit: opened", 20)

        open_shotedit()
        check(True, "shotedit session started")
        b.wait_for("shotedit: isolated app started", 20)
        shotedit_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("121-shotedit.ppm")
            shotedit_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        shotedit_n += 1
            if shotedit_n > 200:
                break
            b.key("r", 0.5)
        check(shotedit_n > 200,
              "shotedit renders in the guest (%d px)"
              % shotedit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SHOTEDIT_BACK")
        check("SHOTEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash shotedit")
        b.wait_for("shotedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Screenshot Editor' "
                   "crashed", 20)
        check(True, "shotedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the shotedit crash: %r"
              % out[:120])
        open_shotedit()
        check(True, "shotedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 90. Image Batch Convert (isolated): behaviour is
        #     verified by imgconv-test.
        def open_imgconv():
            open_launcher(b)
            for _ in range(14):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Image Batch Convert", 20)
            b.wait_for("imgconv: opened", 20)

        open_imgconv()
        check(True, "imgconv session started")
        b.wait_for("imgconv: isolated app started", 20)
        imgconv_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("122-imgconv.ppm")
            imgconv_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        imgconv_n += 1
            if imgconv_n > 200:
                break
            b.key("r", 0.5)
        check(imgconv_n > 200,
              "imgconv renders in the guest (%d px)"
              % imgconv_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo IMGCONV_BACK")
        check("IMGCONV_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash imgconv")
        b.wait_for("imgconv: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Image Batch Convert' "
                   "crashed", 20)
        check(True, "imgconv guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the imgconv crash: %r"
              % out[:120])
        open_imgconv()
        check(True, "imgconv guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 91. Image Compressor (isolated): behaviour is
        #     verified by imgshrink-test.
        def open_imgshrink():
            open_launcher(b)
            for _ in range(14):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Image Compressor", 20)
            b.wait_for("imgshrink: opened", 20)

        open_imgshrink()
        check(True, "imgshrink session started")
        b.wait_for("imgshrink: isolated app started", 20)
        imgshrink_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("123-imgshrink.ppm")
            imgshrink_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        imgshrink_n += 1
            if imgshrink_n > 200:
                break
            b.key("r", 0.5)
        check(imgshrink_n > 200,
              "imgshrink renders in the guest (%d px)"
              % imgshrink_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo IMGSHRINK_BACK")
        check("IMGSHRINK_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash imgshrink")
        b.wait_for("imgshrink: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Image Compressor' "
                   "crashed", 20)
        check(True, "imgshrink guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the imgshrink crash: %r"
              % out[:120])
        open_imgshrink()
        check(True, "imgshrink guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 92. Photo Adjust (isolated): behaviour is
        #     verified by photoedit-test.
        def open_photoedit():
            open_launcher(b)
            for _ in range(15):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Photo Adjust", 20)
            b.wait_for("photoedit: opened", 20)

        open_photoedit()
        check(True, "photoedit session started")
        b.wait_for("photoedit: isolated app started", 20)
        photoedit_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("124-photoedit.ppm")
            photoedit_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        photoedit_n += 1
            if photoedit_n > 200:
                break
            b.key("r", 0.5)
        check(photoedit_n > 200,
              "photoedit renders in the guest (%d px)"
              % photoedit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PHOTOEDIT_BACK")
        check("PHOTOEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash photoedit")
        b.wait_for("photoedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Photo Adjust' "
                   "crashed", 20)
        check(True, "photoedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the photoedit crash: %r"
              % out[:120])
        open_photoedit()
        check(True, "photoedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 93. Music Tag Editor (isolated): behaviour is
        #     verified by tagedit-test.
        def open_tagedit():
            open_launcher(b)
            for _ in range(15):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Music Tag Editor", 20)
            b.wait_for("tagedit: opened", 20)

        open_tagedit()
        check(True, "tagedit session started")
        b.wait_for("tagedit: isolated app started", 20)
        tagedit_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("125-tagedit.ppm")
            tagedit_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        tagedit_n += 1
            if tagedit_n > 200:
                break
            b.key("r", 0.5)
        check(tagedit_n > 200,
              "tagedit renders in the guest (%d px)"
              % tagedit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TAGEDIT_BACK")
        check("TAGEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash tagedit")
        b.wait_for("tagedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Music Tag Editor' "
                   "crashed", 20)
        check(True, "tagedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the tagedit crash: %r"
              % out[:120])
        open_tagedit()
        check(True, "tagedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 94. Podcast Player (isolated): behaviour is
        #     verified by podcast-test.
        def open_podcast():
            open_launcher(b)
            for _ in range(15):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Podcast Player", 20)
            b.wait_for("podcast: opened", 20)

        open_podcast()
        check(True, "podcast session started")
        b.wait_for("podcast: isolated app started", 20)
        podcast_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("126-podcast.ppm")
            podcast_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        podcast_n += 1
            if podcast_n > 200:
                break
            b.key("r", 0.5)
        check(podcast_n > 200,
              "podcast renders in the guest (%d px)"
              % podcast_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PODCAST_BACK")
        check("PODCAST_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash podcast")
        b.wait_for("podcast: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Podcast Player' "
                   "crashed", 20)
        check(True, "podcast guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the podcast crash: %r"
              % out[:120])
        open_podcast()
        check(True, "podcast guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 95. Media Library (isolated): behaviour is
        #     verified by medialib-test.
        def open_medialib():
            open_launcher(b)
            for _ in range(15):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Media Library", 20)
            b.wait_for("medialib: opened", 20)

        open_medialib()
        check(True, "medialib session started")
        b.wait_for("medialib: isolated app started", 20)
        medialib_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("127-medialib.ppm")
            medialib_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        medialib_n += 1
            if medialib_n > 200:
                break
            b.key("r", 0.5)
        check(medialib_n > 200,
              "medialib renders in the guest (%d px)"
              % medialib_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo MEDIALIB_BACK")
        check("MEDIALIB_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash medialib")
        b.wait_for("medialib: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Media Library' "
                   "crashed", 20)
        check(True, "medialib guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the medialib crash: %r"
              % out[:120])
        open_medialib()
        check(True, "medialib guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 96. SVG Editor (isolated): behaviour is
        #     verified by svgedit-test.
        def open_svgedit():
            open_launcher(b)
            for _ in range(15):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: SVG Editor", 20)
            b.wait_for("svgedit: opened", 20)

        open_svgedit()
        check(True, "svgedit session started")
        b.wait_for("svgedit: isolated app started", 20)
        svgedit_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("128-svgedit.ppm")
            svgedit_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        svgedit_n += 1
            if svgedit_n > 200:
                break
            b.key("r", 0.5)
        check(svgedit_n > 200,
              "svgedit renders in the guest (%d px)"
              % svgedit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SVGEDIT_BACK")
        check("SVGEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash svgedit")
        b.wait_for("svgedit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'SVG Editor' "
                   "crashed", 20)
        check(True, "svgedit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the svgedit crash: %r"
              % out[:120])
        open_svgedit()
        check(True, "svgedit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 97. Icon / Pixel Editor (isolated): behaviour is
        #     verified by pixeledit-test.
        def open_pixeledit():
            open_launcher(b)
            for _ in range(15):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Icon / Pixel Editor", 20)
            b.wait_for("pixeledit: opened", 20)

        open_pixeledit()
        check(True, "pixeledit session started")
        b.wait_for("pixeledit: isolated app started", 20)
        pixeledit_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("129-pixeledit.ppm")
            pixeledit_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        pixeledit_n += 1
            if pixeledit_n > 200:
                break
            b.key("r", 0.5)
        check(pixeledit_n > 200,
              "pixeledit renders in the guest (%d px)"
              % pixeledit_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PIXELEDIT_BACK")
        check("PIXELEDIT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash pixeledit")
        b.wait_for("pixeledit: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Icon / Pixel Editor' "
                   "crashed", 20)
        check(True, "pixeledit guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the pixeledit crash: %r"
              % out[:120])
        open_pixeledit()
        check(True, "pixeledit guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 98. Color Palette (isolated): behaviour is
        #     verified by palette-test.
        def open_palette():
            open_launcher(b)
            for _ in range(16):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Color Palette", 20)
            b.wait_for("palette: opened", 20)

        open_palette()
        check(True, "palette session started")
        b.wait_for("palette: isolated app started", 20)
        palette_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("130-palette.ppm")
            palette_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        palette_n += 1
            if palette_n > 200:
                break
            b.key("r", 0.5)
        check(palette_n > 200,
              "palette renders in the guest (%d px)"
              % palette_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PALETTE_BACK")
        check("PALETTE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash palette")
        b.wait_for("palette: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Color Palette' "
                   "crashed", 20)
        check(True, "palette guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the palette crash: %r"
              % out[:120])
        open_palette()
        check(True, "palette guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 99. Watermark (isolated): behaviour is
        #     verified by watermark-test.
        def open_watermark():
            open_launcher(b)
            for _ in range(16):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Watermark", 20)
            b.wait_for("watermark: opened", 20)

        open_watermark()
        check(True, "watermark session started")
        b.wait_for("watermark: isolated app started", 20)
        watermark_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("131-watermark.ppm")
            watermark_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        watermark_n += 1
            if watermark_n > 200:
                break
            b.key("r", 0.5)
        check(watermark_n > 200,
              "watermark renders in the guest (%d px)"
              % watermark_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo WATERMARK_BACK")
        check("WATERMARK_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash watermark")
        b.wait_for("watermark: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Watermark' "
                   "crashed", 20)
        check(True, "watermark guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the watermark crash: %r"
              % out[:120])
        open_watermark()
        check(True, "watermark guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 100. Mosaic / Blur (isolated): behaviour is
        #     verified by mosaic-test.
        def open_mosaic():
            open_launcher(b)
            for _ in range(16):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Mosaic / Blur", 20)
            b.wait_for("mosaic: opened", 20)

        open_mosaic()
        check(True, "mosaic session started")
        b.wait_for("mosaic: isolated app started", 20)
        mosaic_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("132-mosaic.ppm")
            mosaic_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        mosaic_n += 1
            if mosaic_n > 200:
                break
            b.key("r", 0.5)
        check(mosaic_n > 200,
              "mosaic renders in the guest (%d px)"
              % mosaic_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo MOSAIC_BACK")
        check("MOSAIC_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash mosaic")
        b.wait_for("mosaic: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Mosaic / Blur' "
                   "crashed", 20)
        check(True, "mosaic guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the mosaic crash: %r"
              % out[:120])
        open_mosaic()
        check(True, "mosaic guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 101. GIF Animator (isolated): behaviour is
        #     verified by gifanim-test.
        def open_gifanim():
            open_launcher(b)
            for _ in range(16):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: GIF Animator", 20)
            b.wait_for("gifanim: opened", 20)

        open_gifanim()
        check(True, "gifanim session started")
        b.wait_for("gifanim: isolated app started", 20)
        gifanim_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("133-gifanim.ppm")
            gifanim_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        gifanim_n += 1
            if gifanim_n > 200:
                break
            b.key("r", 0.5)
        check(gifanim_n > 200,
              "gifanim renders in the guest (%d px)"
              % gifanim_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo GIFANIM_BACK")
        check("GIFANIM_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash gifanim")
        b.wait_for("gifanim: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'GIF Animator' "
                   "crashed", 20)
        check(True, "gifanim guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the gifanim crash: %r"
              % out[:120])
        open_gifanim()
        check(True, "gifanim guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 102. QR Code (isolated): behaviour is
        #     verified by qrcode-test.
        def open_qrcode():
            open_launcher(b)
            for _ in range(16):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: QR Code", 20)
            b.wait_for("qrcode: opened", 20)

        open_qrcode()
        check(True, "qrcode session started")
        b.wait_for("qrcode: isolated app started", 20)
        qrcode_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("134-qrcode.ppm")
            qrcode_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        qrcode_n += 1
            if qrcode_n > 200:
                break
            b.key("r", 0.5)
        check(qrcode_n > 200,
              "qrcode renders in the guest (%d px)"
              % qrcode_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo QRCODE_BACK")
        check("QRCODE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash qrcode")
        b.wait_for("qrcode: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'QR Code' "
                   "crashed", 20)
        check(True, "qrcode guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the qrcode crash: %r"
              % out[:120])
        open_qrcode()
        check(True, "qrcode guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 103. Barcode (isolated): behaviour is
        #     verified by barcode-test.
        def open_barcode():
            open_launcher(b)
            for _ in range(16):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Barcode", 20)
            b.wait_for("barcode: opened", 20)

        open_barcode()
        check(True, "barcode session started")
        b.wait_for("barcode: isolated app started", 20)
        barcode_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("135-barcode.ppm")
            barcode_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        barcode_n += 1
            if barcode_n > 200:
                break
            b.key("r", 0.5)
        check(barcode_n > 200,
              "barcode renders in the guest (%d px)"
              % barcode_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo BARCODE_BACK")
        check("BARCODE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash barcode")
        b.wait_for("barcode: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Barcode' "
                   "crashed", 20)
        check(True, "barcode guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the barcode crash: %r"
              % out[:120])
        open_barcode()
        check(True, "barcode guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 104. 3D Modeler (isolated): behaviour is
        #     verified by model3d-test.
        def open_model3d():
            open_launcher(b)
            for _ in range(17):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: 3D Modeler", 20)
            b.wait_for("model3d: opened", 20)

        open_model3d()
        check(True, "model3d session started")
        b.wait_for("model3d: isolated app started", 20)
        model3d_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("136-model3d.ppm")
            model3d_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        model3d_n += 1
            if model3d_n > 200:
                break
            b.key("r", 0.5)
        check(model3d_n > 200,
              "model3d renders in the guest (%d px)"
              % model3d_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo MODEL3D_BACK")
        check("MODEL3D_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash model3d")
        b.wait_for("model3d: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app '3D Modeler' "
                   "crashed", 20)
        check(True, "model3d guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the model3d crash: %r"
              % out[:120])
        open_model3d()
        check(True, "model3d guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 105. Color Picker (isolated): behaviour is
        #     verified by colorpick-test.
        def open_colorpick():
            open_launcher(b)
            for _ in range(17):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Color Picker", 20)
            b.wait_for("colorpick: opened", 20)

        open_colorpick()
        check(True, "colorpick session started")
        b.wait_for("colorpick: isolated app started", 20)
        colorpick_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("137-colorpick.ppm")
            colorpick_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        colorpick_n += 1
            if colorpick_n > 200:
                break
            b.key("r", 0.5)
        check(colorpick_n > 200,
              "colorpick renders in the guest (%d px)"
              % colorpick_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo COLORPICK_BACK")
        check("COLORPICK_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash colorpick")
        b.wait_for("colorpick: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Color Picker' "
                   "crashed", 20)
        check(True, "colorpick guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the colorpick crash: %r"
              % out[:120])
        open_colorpick()
        check(True, "colorpick guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 106. Dictionary (isolated): behaviour is
        #     verified by dict-test.
        def open_dict():
            open_launcher(b)
            for _ in range(17):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Dictionary", 20)
            b.wait_for("dict: opened", 20)

        open_dict()
        check(True, "dict session started")
        b.wait_for("dict: isolated app started", 20)
        dict_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("138-dict.ppm")
            dict_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        dict_n += 1
            if dict_n > 200:
                break
            b.key("r", 0.5)
        check(dict_n > 200,
              "dict renders in the guest (%d px)"
              % dict_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo DICT_BACK")
        check("DICT_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash dict")
        b.wait_for("dict: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Dictionary' "
                   "crashed", 20)
        check(True, "dict guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the dict crash: %r"
              % out[:120])
        open_dict()
        check(True, "dict guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 107. Flashcards (isolated): behaviour is
        #     verified by flash-test.
        def open_flashcard():
            open_launcher(b)
            for _ in range(17):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Flashcards", 20)
            b.wait_for("flashcard: opened", 20)

        open_flashcard()
        check(True, "flashcard session started")
        b.wait_for("flashcard: isolated app started", 20)
        flashcard_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("139-flashcard.ppm")
            flashcard_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        flashcard_n += 1
            if flashcard_n > 200:
                break
            b.key("r", 0.5)
        check(flashcard_n > 200,
              "flashcard renders in the guest (%d px)"
              % flashcard_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FLASHCARD_BACK")
        check("FLASHCARD_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash flashcard")
        b.wait_for("flashcard: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Flashcards' "
                   "crashed", 20)
        check(True, "flashcard guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the flashcard crash: %r"
              % out[:120])
        open_flashcard()
        check(True, "flashcard guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 108. Spaced Repetition (isolated): behaviour is
        #     verified by srs-test.
        def open_srs():
            open_launcher(b)
            for _ in range(17):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Spaced Repetition", 20)
            b.wait_for("srs: opened", 20)

        open_srs()
        check(True, "srs session started")
        b.wait_for("srs: isolated app started", 20)
        srs_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("140-srs.ppm")
            srs_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        srs_n += 1
            if srs_n > 200:
                break
            b.key("r", 0.5)
        check(srs_n > 200,
              "srs renders in the guest (%d px)"
              % srs_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo SRS_BACK")
        check("SRS_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash srs")
        b.wait_for("srs: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Spaced Repetition' "
                   "crashed", 20)
        check(True, "srs guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the srs crash: %r"
              % out[:120])
        open_srs()
        check(True, "srs guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 109. Function Graph (isolated): behaviour is
        #     verified by funcgraph-test.
        def open_funcgraph():
            open_launcher(b)
            for _ in range(17):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Function Graph", 20)
            b.wait_for("funcgraph: opened", 20)

        open_funcgraph()
        check(True, "funcgraph session started")
        b.wait_for("funcgraph: isolated app started", 20)
        funcgraph_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("141-funcgraph.ppm")
            funcgraph_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        funcgraph_n += 1
            if funcgraph_n > 200:
                break
            b.key("r", 0.5)
        check(funcgraph_n > 200,
              "funcgraph renders in the guest (%d px)"
              % funcgraph_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo FUNCGRAPH_BACK")
        check("FUNCGRAPH_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash funcgraph")
        b.wait_for("funcgraph: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Function Graph' "
                   "crashed", 20)
        check(True, "funcgraph guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the funcgraph crash: %r"
              % out[:120])
        open_funcgraph()
        check(True, "funcgraph guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 110. Unit Converter (isolated): behaviour is
        #     verified by unitconv-test.
        def open_unitconv():
            open_launcher(b)
            for _ in range(18):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Unit Converter", 20)
            b.wait_for("unitconv: opened", 20)

        open_unitconv()
        check(True, "unitconv session started")
        b.wait_for("unitconv: isolated app started", 20)
        unitconv_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("142-unitconv.ppm")
            unitconv_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        unitconv_n += 1
            if unitconv_n > 200:
                break
            b.key("r", 0.5)
        check(unitconv_n > 200,
              "unitconv renders in the guest (%d px)"
              % unitconv_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo UNITCONV_BACK")
        check("UNITCONV_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash unitconv")
        b.wait_for("unitconv: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Unit Converter' "
                   "crashed", 20)
        check(True, "unitconv guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the unitconv crash: %r"
              % out[:120])
        open_unitconv()
        check(True, "unitconv guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 111. Periodic Table (isolated): behaviour is
        #     verified by ptable-test.
        def open_ptable():
            open_launcher(b)
            for _ in range(18):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Periodic Table", 20)
            b.wait_for("ptable: opened", 20)

        open_ptable()
        check(True, "ptable session started")
        b.wait_for("ptable: isolated app started", 20)
        ptable_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("143-ptable.ppm")
            ptable_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        ptable_n += 1
            if ptable_n > 200:
                break
            b.key("r", 0.5)
        check(ptable_n > 200,
              "ptable renders in the guest (%d px)"
              % ptable_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PTABLE_BACK")
        check("PTABLE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash ptable")
        b.wait_for("ptable: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Periodic Table' "
                   "crashed", 20)
        check(True, "ptable guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the ptable crash: %r"
              % out[:120])
        open_ptable()
        check(True, "ptable guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 112. World Map (isolated): behaviour is
        #     verified by worldmap-test.
        def open_worldmap():
            open_launcher(b)
            for _ in range(18):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: World Map", 20)
            b.wait_for("worldmap: opened", 20)

        open_worldmap()
        check(True, "worldmap session started")
        b.wait_for("worldmap: isolated app started", 20)
        worldmap_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("144-worldmap.ppm")
            worldmap_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        worldmap_n += 1
            if worldmap_n > 200:
                break
            b.key("r", 0.5)
        check(worldmap_n > 200,
              "worldmap renders in the guest (%d px)"
              % worldmap_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo WORLDMAP_BACK")
        check("WORLDMAP_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash worldmap")
        b.wait_for("worldmap: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'World Map' "
                   "crashed", 20)
        check(True, "worldmap guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the worldmap crash: %r"
              % out[:120])
        open_worldmap()
        check(True, "worldmap guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 113. Typing Practice (isolated): behaviour is
        #     verified by typing-test.
        def open_typing():
            open_launcher(b)
            for _ in range(18):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Typing Practice", 20)
            b.wait_for("typing: opened", 20)

        open_typing()
        check(True, "typing session started")
        b.wait_for("typing: isolated app started", 20)
        typing_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("145-typing.ppm")
            typing_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        typing_n += 1
            if typing_n > 200:
                break
            b.key("r", 0.5)
        check(typing_n > 200,
              "typing renders in the guest (%d px)"
              % typing_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TYPING_BACK")
        check("TYPING_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash typing")
        b.wait_for("typing: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Typing Practice' "
                   "crashed", 20)
        check(True, "typing guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the typing crash: %r"
              % out[:120])
        open_typing()
        check(True, "typing guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 114. Programming Lessons (isolated): behaviour is
        #     verified by proglearn-test.
        def open_proglearn():
            open_launcher(b)
            for _ in range(18):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Programming Lessons", 20)
            b.wait_for("proglearn: opened", 20)

        open_proglearn()
        check(True, "proglearn session started")
        b.wait_for("proglearn: isolated app started", 20)
        proglearn_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("146-proglearn.ppm")
            proglearn_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        proglearn_n += 1
            if proglearn_n > 200:
                break
            b.key("r", 0.5)
        check(proglearn_n > 200,
              "proglearn renders in the guest (%d px)"
              % proglearn_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo PROGLEARN_BACK")
        check("PROGLEARN_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash proglearn")
        b.wait_for("proglearn: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Programming Lessons' "
                   "crashed", 20)
        check(True, "proglearn guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the proglearn crash: %r"
              % out[:120])
        open_proglearn()
        check(True, "proglearn guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 115. Reading Log (isolated): behaviour is
        #     verified by books-test.
        def open_books():
            open_launcher(b)
            for _ in range(18):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Reading Log", 20)
            b.wait_for("books: opened", 20)

        open_books()
        check(True, "books session started")
        b.wait_for("books: isolated app started", 20)
        books_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("147-books.ppm")
            books_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        books_n += 1
            if books_n > 200:
                break
            b.key("r", 0.5)
        check(books_n > 200,
              "books renders in the guest (%d px)"
              % books_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo BOOKS_BACK")
        check("BOOKS_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash books")
        b.wait_for("books: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Reading Log' "
                   "crashed", 20)
        check(True, "books guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the books crash: %r"
              % out[:120])
        open_books()
        check(True, "books guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 116. Screen Reader (isolated): behaviour is
        #     verified by reader-test.
        def open_reader():
            open_launcher(b)
            for _ in range(19):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Screen Reader", 20)
            b.wait_for("reader: opened", 20)

        open_reader()
        check(True, "reader session started")
        b.wait_for("reader: isolated app started", 20)
        reader_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("148-reader.ppm")
            reader_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        reader_n += 1
            if reader_n > 200:
                break
            b.key("r", 0.5)
        check(reader_n > 200,
              "reader renders in the guest (%d px)"
              % reader_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo READER_BACK")
        check("READER_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash reader")
        b.wait_for("reader: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Screen Reader' "
                   "crashed", 20)
        check(True, "reader guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the reader crash: %r"
              % out[:120])
        open_reader()
        check(True, "reader guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 117. Magnifier (isolated): behaviour is
        #     verified by magnify-test.
        def open_magnify():
            open_launcher(b)
            for _ in range(19):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Magnifier", 20)
            b.wait_for("magnify: opened", 20)

        open_magnify()
        check(True, "magnify session started")
        b.wait_for("magnify: isolated app started", 20)
        magnify_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("149-magnify.ppm")
            magnify_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        magnify_n += 1
            if magnify_n > 200:
                break
            b.key("r", 0.5)
        check(magnify_n > 200,
              "magnify renders in the guest (%d px)"
              % magnify_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo MAGNIFY_BACK")
        check("MAGNIFY_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash magnify")
        b.wait_for("magnify: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Magnifier' "
                   "crashed", 20)
        check(True, "magnify guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the magnify crash: %r"
              % out[:120])
        open_magnify()
        check(True, "magnify guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 118. On-Screen Keyboard (isolated): behaviour is
        #     verified by oskapp-test.
        def open_oskapp():
            open_launcher(b)
            for _ in range(19):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: On-Screen Keyboard", 20)
            b.wait_for("oskapp: opened", 20)

        open_oskapp()
        check(True, "oskapp session started")
        b.wait_for("oskapp: isolated app started", 20)
        oskapp_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("150-oskapp.ppm")
            oskapp_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        oskapp_n += 1
            if oskapp_n > 200:
                break
            b.key("r", 0.5)
        check(oskapp_n > 200,
              "oskapp renders in the guest (%d px)"
              % oskapp_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo OSKAPP_BACK")
        check("OSKAPP_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash oskapp")
        b.wait_for("oskapp: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'On-Screen Keyboard' "
                   "crashed", 20)
        check(True, "oskapp guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the oskapp crash: %r"
              % out[:120])
        open_oskapp()
        check(True, "oskapp guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 119. Transcription (isolated): behaviour is
        #     verified by transcribe-test.
        def open_transcribe():
            open_launcher(b)
            for _ in range(19):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Transcription", 20)
            b.wait_for("transcribe: opened", 20)

        open_transcribe()
        check(True, "transcribe session started")
        b.wait_for("transcribe: isolated app started", 20)
        transcribe_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("151-transcribe.ppm")
            transcribe_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        transcribe_n += 1
            if transcribe_n > 200:
                break
            b.key("r", 0.5)
        check(transcribe_n > 200,
              "transcribe renders in the guest (%d px)"
              % transcribe_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo TRANSCRIBE_BACK")
        check("TRANSCRIBE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash transcribe")
        b.wait_for("transcribe: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Transcription' "
                   "crashed", 20)
        check(True, "transcribe guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the transcribe crash: %r"
              % out[:120])
        open_transcribe()
        check(True, "transcribe guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 120. Key Remap (isolated): behaviour is
        #     verified by keyremap-test.
        def open_keyremap():
            open_launcher(b)
            for _ in range(19):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Key Remap", 20)
            b.wait_for("keyremap: opened", 20)

        open_keyremap()
        check(True, "keyremap session started")
        b.wait_for("keyremap: isolated app started", 20)
        keyremap_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("152-keyremap.ppm")
            keyremap_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        keyremap_n += 1
            if keyremap_n > 200:
                break
            b.key("down", 0.5)
        check(keyremap_n > 200,
              "keyremap renders in the guest (%d px)"
              % keyremap_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo KEYREMAP_BACK")
        check("KEYREMAP_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash keyremap")
        b.wait_for("keyremap: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Key Remap' "
                   "crashed", 20)
        check(True, "keyremap guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the keyremap crash: %r"
              % out[:120])
        open_keyremap()
        check(True, "keyremap guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 121. Color Vision Simulator (isolated):
        #     behaviour is verified by cvdsim-test.
        def open_cvdsim():
            open_launcher(b)
            for _ in range(19):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Color Vision Simulator", 20)
            b.wait_for("cvdsim: opened", 20)

        open_cvdsim()
        check(True, "cvdsim session started")
        b.wait_for("cvdsim: isolated app started", 20)
        cvdsim_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("153-cvdsim.ppm")
            cvdsim_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        cvdsim_n += 1
            if cvdsim_n > 200:
                break
        check(cvdsim_n > 200,
              "cvdsim renders in the guest (%d px)"
              % cvdsim_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CVDSIM_BACK")
        check("CVDSIM_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash cvdsim")
        b.wait_for("cvdsim: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Color Vision Simulator' "
                   "crashed", 20)
        check(True, "cvdsim guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the cvdsim crash: %r"
              % out[:120])
        open_cvdsim()
        check(True, "cvdsim guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 122. Pointer Assist (isolated):
        #     behaviour is verified by pointer-test.
        def open_pointer():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Pointer Assist", 20)
            b.wait_for("pointer: opened", 20)

        open_pointer()
        check(True, "pointer session started")
        b.wait_for("pointer: isolated app started", 20)
        b.wait_for("pointer: ready speed", 20)
        pointer_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("154-pointer.ppm")
            pointer_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        pointer_n += 1
            if pointer_n > 200:
                break
        check(pointer_n > 200,
              "pointer renders in the guest (%d px)"
              % pointer_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo POINTER_BACK")
        check("POINTER_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash pointer")
        b.wait_for("pointer: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Pointer Assist' "
                   "crashed", 20)
        check(True, "pointer guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the pointer crash: %r"
              % out[:120])
        open_pointer()
        check(True, "pointer guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 123. Braille Converter (isolated):
        #     behaviour is verified by braille-test.
        def open_braille():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Braille Converter", 20)
            b.wait_for("braille: opened", 20)

        open_braille()
        check(True, "braille session started")
        b.wait_for("braille: isolated app started", 20)
        b.wait_for("braille: ready cells 12", 20)
        braille_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("155-braille.ppm")
            braille_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        braille_n += 1
            if braille_n > 200:
                break
        check(braille_n > 200,
              "braille renders in the guest (%d px)"
              % braille_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo BRAILLE_BACK")
        check("BRAILLE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash braille")
        b.wait_for("braille: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Braille Converter' "
                   "crashed", 20)
        check(True, "braille guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the braille crash: %r"
              % out[:120])
        open_braille()
        check(True, "braille guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 124. Caption Maker (isolated): behaviour is
        #     verified by captions-test.
        def open_captions():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(2):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Caption Maker", 20)
            b.wait_for("captions: opened", 20)

        open_captions()
        check(True, "captions session started")
        b.wait_for("captions: isolated app started", 20)
        captions_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("156-captions.ppm")
            captions_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        captions_n += 1
            if captions_n > 200:
                break
        check(captions_n > 200,
              "captions renders in the guest (%d px)"
              % captions_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo CAPTIONS_BACK")
        check("CAPTIONS_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash captions")
        b.wait_for("captions: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Caption Maker' "
                   "crashed", 20)
        check(True, "captions guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the captions crash: %r"
              % out[:120])
        open_captions()
        check(True, "captions guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 125. Gesture Settings (isolated): behaviour is
        #     verified by gesture-test.
        def open_gesture():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(3):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Gesture Settings", 20)
            b.wait_for("gesture: opened", 20)

        open_gesture()
        check(True, "gesture session started")
        b.wait_for("gesture: isolated app started", 20)
        gesture_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("157-gesture.ppm")
            gesture_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        gesture_n += 1
            if gesture_n > 200:
                break
        check(gesture_n > 200,
              "gesture renders in the guest (%d px)"
              % gesture_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo GESTURE_BACK")
        check("GESTURE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash gesture")
        b.wait_for("gesture: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Gesture Settings' "
                   "crashed", 20)
        check(True, "gesture guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the gesture crash: %r"
              % out[:120])
        open_gesture()
        check(True, "gesture guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 126. Household Ledger (isolated): behaviour is
        #     verified by kakeibo-test.
        def open_kakeibo():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Household Ledger", 20)
            b.wait_for("kakeibo: opened", 20)

        open_kakeibo()
        check(True, "kakeibo session started")
        b.wait_for("kakeibo: isolated app started", 20)
        kakeibo_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("158-kakeibo.ppm")
            kakeibo_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        kakeibo_n += 1
            if kakeibo_n > 200:
                break
        check(kakeibo_n > 200,
              "kakeibo renders in the guest (%d px)"
              % kakeibo_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo KAKEIBO_BACK")
        check("KAKEIBO_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash kakeibo")
        b.wait_for("kakeibo: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Household Ledger' "
                   "crashed", 20)
        check(True, "kakeibo guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the kakeibo crash: %r"
              % out[:120])
        open_kakeibo()
        check(True, "kakeibo guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 127. Health Log (isolated): behaviour is
        #     verified by health-test.
        def open_health():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Health Log", 20)
            b.wait_for("health: opened", 20)

        open_health()
        check(True, "health session started")
        b.wait_for("health: isolated app started", 20)
        health_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("159-health.ppm")
            health_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        health_n += 1
            if health_n > 200:
                break
        check(health_n > 200,
              "health renders in the guest (%d px)"
              % health_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo HEALTH_BACK")
        check("HEALTH_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash health")
        b.wait_for("health: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Health Log' "
                   "crashed", 20)
        check(True, "health guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the health crash: %r"
              % out[:120])
        open_health()
        check(True, "health guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 128. Recipe Manager (isolated): behaviour is
        #     verified by recipe-test.
        def open_recipe():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(6):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Recipe Manager", 20)
            b.wait_for("recipe: opened", 20)

        open_recipe()
        check(True, "recipe session started")
        b.wait_for("recipe: isolated app started", 20)
        recipe_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("160-recipe.ppm")
            recipe_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        recipe_n += 1
            if recipe_n > 200:
                break
        check(recipe_n > 200,
              "recipe renders in the guest (%d px)"
              % recipe_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo RECIPE_BACK")
        check("RECIPE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash recipe")
        b.wait_for("recipe: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Recipe Manager' "
                   "crashed", 20)
        check(True, "recipe guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the recipe crash: %r"
              % out[:120])
        open_recipe()
        check(True, "recipe guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 129. Weather (isolated): behaviour is
        #     verified by weather-test.
        def open_weather():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(7):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Weather", 20)
            b.wait_for("weather: opened", 20)

        open_weather()
        check(True, "weather session started")
        b.wait_for("weather: isolated app started", 20)
        weather_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("161-weather.ppm")
            weather_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        weather_n += 1
            if weather_n > 200:
                break
        check(weather_n > 200,
              "weather renders in the guest (%d px)"
              % weather_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo WEATHER_BACK")
        check("WEATHER_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash weather")
        b.wait_for("weather: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Weather' "
                   "crashed", 20)
        check(True, "weather guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the weather crash: %r"
              % out[:120])
        open_weather()
        check(True, "weather guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 130. Offline Map (isolated): behaviour is
        #     verified by offmap-test.
        def open_offmap():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(8):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Offline Map", 20)
            b.wait_for("offmap: opened", 20)

        open_offmap()
        check(True, "offmap session started")
        b.wait_for("offmap: isolated app started", 20)
        offmap_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("162-offmap.ppm")
            offmap_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        offmap_n += 1
            if offmap_n > 200:
                break
        check(offmap_n > 200,
              "offmap renders in the guest (%d px)"
              % offmap_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo OFFMAP_BACK")
        check("OFFMAP_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash offmap")
        b.wait_for("offmap: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Offline Map' "
                   "crashed", 20)
        check(True, "offmap guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the offmap crash: %r"
              % out[:120])
        open_offmap()
        check(True, "offmap guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 131. World Clock (isolated): behaviour is
        #     verified by worldclock-test.
        def open_worldclock():
            open_launcher(b)
            for _ in range(20):
                b.key("down", 0.2)
            for _ in range(9):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: World Clock", 20)
            b.wait_for("worldclock: opened", 20)

        open_worldclock()
        check(True, "worldclock session started")
        b.wait_for("worldclock: isolated app started", 20)
        worldclock_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("163-worldclock.ppm")
            worldclock_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        worldclock_n += 1
            if worldclock_n > 200:
                break
        check(worldclock_n > 200,
              "worldclock renders in the guest (%d px)"
              % worldclock_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo WORLDCLOCK_BACK")
        check("WORLDCLOCK_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash worldclock")
        b.wait_for("worldclock: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'World Clock' "
                   "crashed", 20)
        check(True, "worldclock guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the worldclock crash: %r"
              % out[:120])
        open_worldclock()
        check(True, "worldclock guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 132. Pomodoro Timer (isolated): behaviour is
        #     verified by pomodoro-test.
        def open_pomodoro():
            open_launcher(b)
            for _ in range(21):
                b.key("down", 0.2)
            for _ in range(4):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Pomodoro Timer", 20)
            b.wait_for("pomodoro: opened", 20)

        open_pomodoro()
        check(True, "pomodoro session started")
        b.wait_for("pomodoro: isolated app started", 20)
        pomodoro_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("1132-pomodoro.ppm")
            pomodoro_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        pomodoro_n += 1
            if pomodoro_n > 200:
                break
        check(pomodoro_n > 200,
              "pomodoro renders in the guest (%d px)"
              % pomodoro_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo POMODORO_BACK")
        check("POMODORO_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash pomodoro")
        b.wait_for("pomodoro: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Pomodoro Timer' "
                   "crashed", 20)
        check(True, "pomodoro guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the pomodoro crash: %r"
              % out[:120])
        open_pomodoro()
        check(True, "pomodoro guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 133. Roulette (isolated): behaviour is
        #     verified by roulette-test.
        def open_roulette():
            open_launcher(b)
            for _ in range(21):
                b.key("down", 0.2)
            for _ in range(5):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Roulette", 20)
            b.wait_for("roulette: opened", 20)

        open_roulette()
        check(True, "roulette session started")
        b.wait_for("roulette: isolated app started", 20)
        roulette_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("1133-roulette.ppm")
            roulette_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        roulette_n += 1
            if roulette_n > 200:
                break
        check(roulette_n > 200,
              "roulette renders in the guest (%d px)"
              % roulette_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo ROULETTE_BACK")
        check("ROULETTE_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash roulette")
        b.wait_for("roulette: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Roulette' "
                   "crashed", 20)
        check(True, "roulette guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the roulette crash: %r"
              % out[:120])
        open_roulette()
        check(True, "roulette guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 134. EPUB Reader (isolated): behaviour is
        #     verified by epub-test.
        def open_epub():
            open_launcher(b)
            for _ in range(22):
                b.key("down", 0.2)
            for _ in range(0):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: EPUB Reader", 20)
            b.wait_for("epub: opened", 20)

        open_epub()
        check(True, "epub session started")
        b.wait_for("epub: isolated app started", 20)
        epub_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("1134-epub.ppm")
            epub_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        epub_n += 1
            if epub_n > 200:
                break
        check(epub_n > 200,
              "epub renders in the guest (%d px)"
              % epub_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo EPUB_BACK")
        check("EPUB_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash epub")
        b.wait_for("epub: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'EPUB Reader' "
                   "crashed", 20)
        check(True, "epub guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the epub crash: %r"
              % out[:120])
        open_epub()
        check(True, "epub guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)


        # 135. Board Games (isolated): behaviour is
        #     verified by boardgames-test.
        def open_boardgames():
            open_launcher(b)
            for _ in range(22):
                b.key("down", 0.2)
            for _ in range(1):
                b.key("right", 0.2)
            b.key("ret", 1.0)
            b.wait_for("launcher: Board Games", 20)
            b.wait_for("boardgames: opened", 20)

        open_boardgames()
        check(True, "boardgames session started")
        b.wait_for("boardgames: isolated app started", 20)
        boardgames_n = 0
        for _try in range(15):
            time.sleep(1.0)
            w, h, raw = b.screendump("1135-boardgames.ppm")
            boardgames_n = 0
            for _yy in range(cy0 + 8, min(h, cy0 + 430)):
                _base = _yy * w * 3
                for _xx in range(cx0 + 8, min(w, cx0 + 900)):
                    _i = _base + _xx * 3
                    if raw[_i] + raw[_i + 1] + raw[_i + 2] > 330:
                        boardgames_n += 1
            if boardgames_n > 200:
                break
        check(boardgames_n > 200,
              "boardgames renders in the guest (%d px)"
              % boardgames_n)
        b.key("esc", 1.0)
        out = b.cmd_output("echo BOARDGAMES_BACK")
        check("BOARDGAMES_BACK" in out,
              "Esc returned to the terminal: %r"
              % out[:120])
        b.send("appisol crash boardgames")
        b.wait_for("boardgames: faulting now (on purpose)",
                   20)
        b.wait_for("guest fault", 20)
        b.wait_for("isolated app 'Board Games' "
                   "crashed", 20)
        check(True, "boardgames guest crash contained")
        out = b.cmd_output("echo SHELL_OK")
        check("SHELL_OK" in out,
              "shell alive after the boardgames crash: %r"
              % out[:120])
        open_boardgames()
        check(True, "boardgames guest restarted on reopen")
        b.key("esc", 1.0)
        time.sleep(1.0)

        # 136. Back to the terminal with the app
        #     sessions suspended. Each session holds a
        #     full-screen surface, so at 64 apps the
        #     self-test guest only starts by evicting
        #     the oldest suspended session under memory
        #     pressure (guisess logs the eviction). The
        #     crash test must still pass.
        #    (Switching modes prints no new prompt — the shell
        #    is already waiting in its line reader.)
        b.key("f1", 1.0)
        b.send("appisol test")
        b.wait_for("appisol: self-test PASSED", 30)
        check(True, "crash test passes with app sessions alive")
        b.send("ver")
        b.wait_for("prismos> ", 20)
        check(True, "shell alive at the end")

        print("APP ISOLATION TEST PASSED")
        return 0
    except Failure as e:
        print("MISSING: %s" % e)
        return 1
    finally:
        b.stop()
        store_server.shutdown()
        browser_server.shutdown()
        mail_smtp.stop()
        mail_pop3.stop()


if __name__ == "__main__":
    sys.exit(main())
