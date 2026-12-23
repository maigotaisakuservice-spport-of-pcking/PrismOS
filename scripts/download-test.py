#!/usr/bin/env python3
"""Download Manager test (batch 43, 59/110).

A real HTTP server on the host (reached at 10.0.2.2
through QEMU user networking) serves a body slowly
(drip feed) with Range support. The body fits the
shell cat output limit so the saved file can be
compared byte for byte. The download
is started from the app, paused part-way, and resumed:
the server must see a Range request starting exactly
at the paused byte count and answer 206, and the
saved file must match the body byte for byte (checked
by counting and comparing its lines through the
shell). A second download over HTTPS (self-signed,
TLS 1.2, certificate pinning on first use) proves the
secure path and its saved file. Opened from the
launcher (Down x13, Right x4).
"""
import importlib.util
import os
import re
import socket
import ssl
import subprocess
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
SCALE = float(os.environ.get("PRISM_TEST_DELAY_SCALE", "1"))
ai = _load("appisolation_test", "appisolation-test.py")
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-download.img")
sg.LOG = os.path.join(ROOT, "build", "boot-download.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-download.sock")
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

PORT = 18082
TLS_PORT = 18083

def make_body(tag, lines):
    out = []
    for i in range(lines):
        line = ("%s%05d:" % (tag, i)).encode()
        line = line + b"x" * (63 - len(line)) + b"\n"
        out.append(line)
    return b"".join(out)

BODY = make_body("DL", 120)        # 7680 bytes
SECURE = make_body("SEC", 80)      # 5120 bytes
REQUESTS = []                      # (path, range_start)
REQ_LOCK = threading.Lock()

def read_request(conn):
    f = conn.makefile("rb")
    line = f.readline().decode("utf-8", "replace")
    if not line:
        return None
    headers = {}
    while True:
        h = f.readline().decode("utf-8", "replace")
        if not h or h in ("\r\n", "\n"):
            break
        if ":" in h:
            k, v = h.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    parts = line.split()
    path = parts[1] if len(parts) >= 2 else "/"
    return path, headers

def respond(conn, path, headers):
    range_start = None
    rng = headers.get("range", "")
    m = re.match(r"bytes=(\d+)-", rng)
    if m:
        range_start = int(m.group(1))
    with REQ_LOCK:
        REQUESTS.append((path, range_start))
    if path == "/slow.bin":
        body = BODY
        drip = True
    elif path == "/secure.txt":
        body = SECURE
        drip = False
    else:
        payload = b"not here"
        conn.sendall(
            b"HTTP/1.1 404 Not Found\r\n"
            b"Content-Length: %d\r\n"
            b"Connection: close\r\n\r\n" % len(payload)
            + payload)
        return
    if range_start is not None and range_start > 0:
        part = body[range_start:]
        head = ("HTTP/1.1 206 Partial Content\r\n"
                "Content-Length: %d\r\n"
                "Content-Range: bytes %d-%d/%d\r\n"
                "Accept-Ranges: bytes\r\n"
                "Connection: close\r\n\r\n"
                % (len(part), range_start,
                   len(body) - 1, len(body)))
        conn.sendall(head.encode())
    else:
        part = body
        head = ("HTTP/1.1 200 OK\r\n"
                "Content-Length: %d\r\n"
                "Accept-Ranges: bytes\r\n"
                "Connection: close\r\n\r\n" % len(part))
        conn.sendall(head.encode())
    if drip:
        # Slow enough that the guest can pause part-way:
        # 1KB every 0.3s over ~3.6s for the whole body.
        for i in range(0, len(part), 1024):
            conn.sendall(part[i:i + 1024])
            time.sleep(0.3)
    else:
        conn.sendall(part)

def serve(port, tls_ctx=None):
    srv = socket.socket(socket.AF_INET,
                        socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET,
                   socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", port))
    srv.listen(8)
    srv.settimeout(1.0)
    while True:
        try:
            conn, _ = srv.accept()
        except socket.timeout:
            continue
        except OSError:
            return
        def handle(c=conn):
            try:
                c.settimeout(30)
                if tls_ctx is not None:
                    c = tls_ctx.wrap_socket(
                        c, server_side=True)
                req = read_request(c)
                if req is not None:
                    respond(c, *req)
            except (OSError, ssl.SSLError):
                pass
            finally:
                try:
                    c.close()
                except OSError:
                    pass
        threading.Thread(target=handle,
                         daemon=True).start()

def make_cert():
    cert = os.path.join(ROOT, "build",
                        "download-cert.pem")
    key = os.path.join(ROOT, "build",
                       "download-cert-key.pem")
    subprocess.run(
        ["openssl", "req", "-x509", "-newkey",
         "rsa:2048", "-keyout", key, "-out", cert,
         "-days", "2", "-nodes", "-subj", "/CN=10.0.2.2"],
        check=True, capture_output=True)
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    # The guest speaks TLS 1.2 with RSA key exchange
    # and AES-128-GCM only; pin the server to that.
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers("AES128-GCM-SHA256")
    ctx.load_cert_chain(cert, key)
    return ctx

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-download")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        if os.path.exists(path):
            os.unlink(path)
        b.hmp("screendump %s" % path)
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
        b.hmp("mouse_button 1"); time.sleep(1.2 * SCALE)
        b.hmp("mouse_button 0"); time.sleep(0.5 * SCALE)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5 * SCALE)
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
    # The desktop (and its taskbar) comes up after the
    # welcome line; clicking before that loses the click.
    b.wait_for("desktop: ready", 60, "desktop ready")
    time.sleep(1.0 * SCALE)

def open_app(b):
    for _ in range(5):
        b.mouse_to(550, 776); b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8,
                       "launcher opens"); break
        except sg.SettingsGuiTestFailure:
            continue
    else:
        raise Failure("launcher did not open")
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

def main():
    os.chdir(ROOT)
    threading.Thread(target=serve, args=(PORT,),
                     daemon=True).start()
    threading.Thread(target=serve,
                     args=(TLS_PORT, make_cert()),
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
        b.wait_for("download: isolated app started", 30,
                   "guest running")
        time.sleep(1.0 * SCALE)
        # Queue the slow download. Enter on the URL
        # suggests slow.bin; Enter again adds it.
        type_text(b, "http://10.0.2.2:%d/slow.bin\n" % PORT)
        time.sleep(0.8 * SCALE)
        b.key("ret", 1.0)
        b.wait_for("download: queued host=10.0.2.2 "
                   "name=slow.bin", 20, "queued")
        b.wait_for("download: started host=10.0.2.2 "
                   "name=slow.bin range=0", 30, "started")
        print("ok: download started")
        # Wait for real progress, then pause.
        b.wait_for("download: progress received=", 60,
                   "progress logged")
        time.sleep(0.5 * SCALE)
        b.key("p", 1.0)
        b.wait_for("download: paused received=", 30,
                   "paused")
        m = re.findall(r"download: paused received=(\d+)",
                       serial_text(b))
        check(m, "paused byte count logged")
        paused = int(m[-1])
        check(0 < paused < len(BODY),
              "paused part-way (%d of %d bytes)"
              % (paused, len(BODY)))
        with REQ_LOCK:
            reqs = list(REQUESTS)
        check(reqs == [("/slow.bin", None)],
              "server saw one plain GET so far: %r"
              % (reqs,))
        # Resume: must send Range from the paused count.
        b.key("r", 1.0)
        b.wait_for("download: resumed range=%d" % paused,
                   60, "resumed with Range")
        print("ok: resumed from byte %d" % paused)
        b.wait_for("download: done name=slow.bin "
                   "bytes=%d" % len(BODY), 180,
                   "download completes")
        print("ok: download completed after resume")
        with REQ_LOCK:
            reqs = list(REQUESTS)
        check(reqs == [("/slow.bin", None),
                       ("/slow.bin", paused)],
              "server saw Range resume at %d: %r"
              % (paused, reqs))
        # The saved file must match the body exactly.
        b.key("esc", 1.0)
        out = b.cmd_output("cat slow.bin", timeout=90)
        lines = [ln for ln in out.splitlines()
                 if ln.startswith("DL")]
        check(len(lines) == len(BODY) // 64,
              "saved file has all %d lines (%d)"
              % (len(BODY) // 64, len(lines)))
        expect_first = BODY[:63].decode()
        expect_last = BODY[-64:-1].decode()
        check(lines[0] == expect_first and
              lines[-1] == expect_last,
              "saved file first/last lines match")
        rebuilt = ("\n".join(lines) + "\n").encode()
        check(rebuilt == BODY,
              "saved file matches the body byte for byte")
        # HTTPS download with certificate pinning.
        open_app(b)
        time.sleep(1.0 * SCALE)
        b.key("tab", 0.6)   # list -> URL field
        type_text(
            b,
            "https://10.0.2.2:%d/secure.txt\n" % TLS_PORT)
        time.sleep(0.8 * SCALE)
        b.key("ret", 1.0)
        b.wait_for("download: done name=secure.txt "
                   "bytes=%d" % len(SECURE), 180,
                   "https download completes")
        check("download: new certificate pin saved"
              in serial_text(b),
              "certificate pin saved on first use")
        print("ok: https download completed")
        b.key("esc", 1.0)
        out = b.cmd_output("cat secure.txt", timeout=60)
        lines = [ln for ln in out.splitlines()
                 if ln.startswith("SEC")]
        rebuilt = ("\n".join(lines) + "\n").encode()
        check(rebuilt == SECURE,
              "https saved file matches byte for byte")
        out = b.cmd_output("echo DOWNLOAD_DONE")
        check("DOWNLOAD_DONE" in out,
              "shell alive at the end")
        print("DOWNLOAD TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("DOWNLOAD TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("DOWNLOAD TEST FAILED:", e)
        sys.exit(1)
