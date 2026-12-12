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
        self.proc = subprocess.Popen(
            [QEMU, "-cdrom", ISO, "-boot", "d", "-m", "256M",
             "-serial", "stdio",
             "-monitor", "unix:%s,server,nowait" % MON,
             "-display", "vnc=:11",
             "-netdev", "user,id=net0",
             "-device", "e1000,netdev=net0",
             "-device", "sb16,audiodev=snd0",
             "-audiodev", "none,id=snd0",
             "-no-reboot"],
            stdin=s, stdout=s, stderr=subprocess.DEVNULL,
            close_fds=True)
        os.close(s)
        self.mon = None
        for _ in range(50):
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
            raise Failure("monitor socket not available")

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

    def wait_for(self, needle, timeout=60):
        end = time.time() + timeout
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
        time.sleep(0.3)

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
        time.sleep(delay)

    def mouse_move(self, dx, dy):
        self.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)

    def mouse_click(self):
        # A short press can fall entirely between two guest
        # polls under load (the guest edge-detects the polled
        # button state), losing the click; hold it longer,
        # like the power-menu test does.
        self.hmp("mouse_button 1")
        time.sleep(1.2)
        self.hmp("mouse_button 0")
        time.sleep(0.5)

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
        for _ in range(24):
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
        path = os.path.join(SHOT_DIR, name)
        self.hmp("screendump %s" % path)
        time.sleep(0.3)
        return read_ppm(path)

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
    # sit anywhere in a ~130-row list, so sweep well past
    # the top (extra Ups clamp at row 0).
    for _ in range(140):
        b.key("up", 0.08)
    for _ in range(idx):
        b.key("down", 0.15)


_KEYMAP = {".": "dot", "-": "minus", "_": "shift-minus",
           "@": "shift-2", ":": "shift-semicolon",
           "/": "slash"}


def type_name(b, name):
    for ch in name:
        b.key(_KEYMAP.get(ch, ch), 0.06)


def clear_and_type(b, old_len, name):
    for _ in range(old_len + 2):
        b.key("backspace", 0.06)
    type_name(b, name)
    b.key("ret", 0.4)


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
        b.wait_for("video: 24 frames", 20)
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
        b.key("ret", 0.8)
        w, h, raw = b.screendump("51-settings-sec-refused.ppm")
        rows = (win_h - 48) // 20
        st_n = count_near(raw, w, h, cx0 + 260,
                          cy0 + 8 + (rows - 3) * 20,
                          cx0 + 700, cy0 + 8 + (rows - 2) * 20,
                          ACCENT, 40)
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

        # 29. Back to the terminal; the twenty-seven sessions
        #    stay alive (suspended). The crash test must
        #    still pass.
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
