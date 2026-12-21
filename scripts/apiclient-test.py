#!/usr/bin/env python3
"""API Client test (110-app program batch 27): the
isolated API Client guest talks to a real HTTP and
HTTPS server on the host (reached at 10.0.2.2 through
QEMU user networking).

Verified end to end:
- GET with a JSON response (pretty-printed by the
  guest), POST /echo with a JSON body and an
  Authorization header (the server proves both
  arrived; the history entry drops the secret
  header), a chunked response, a 404, and an HTTPS
  GET twice (first use stores the certificate pin,
  second matches it).
- Saving the POST request by name (secret header
  not saved), loading it back from the saved list
  and re-sending (the server proves the
  Authorization header is now absent).
- History list load and delete, Japanese input
  through the IME bridge, mouse clicks on the
  method button and the panes.
- After a reboot the history and the saved request
  are still there (VFS persistence).

The app has no default shortcut key (the Ctrl
letters are exhausted), so it is opened from the
launcher with the keyboard: Start button,
Down x8 + Right x2 to the 51st tile, Enter.
"""
import importlib.util
import os
import socket
import ssl
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, "..")
sys.path.insert(0, HERE)

HTTP_PORT = 18080
HTTPS_PORT = 18443


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


ai = _load("appisolation_test", "appisolation-test.py")
sg = _load("settings_gui_test", "settings-gui-test.py")
sg.DISK = os.path.join(ROOT, "build",
                       "test-disk-apiclient.img")
sg.LOG = os.path.join(ROOT, "build", "boot-apiclient.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-apiclient.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-apiclient")

# The settings-gui Boot has no explicit NIC; add the
# user-net e1000 the guest stack drives (10.0.2.2 is
# the host).
_orig_popen = sg.subprocess.Popen


def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        args = list(args) + ["-netdev", "user,id=net0",
                             "-device",
                             "e1000,netdev=net0"]
    return _orig_popen(args, **kw)


sg.subprocess.Popen = _popen


class ApiFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise ApiFailure(what)
    print("ok:", what)


# ---- host-side servers ----

# Every request the servers saw:
# (method, path, headers dict lower-cased, body bytes)
SEEN = []
SEEN_LOCK = threading.Lock()


def record(method, path, headers, body):
    with SEEN_LOCK:
        SEEN.append((method, path, headers, body))


def seen_count():
    with SEEN_LOCK:
        return len(SEEN)


def seen_last():
    with SEEN_LOCK:
        return SEEN[-1]


def read_request(conn):
    data = b""
    while b"\r\n\r\n" not in data:
        chunk = conn.recv(4096)
        if not chunk:
            return None
        data += chunk
    head, _, rest = data.partition(b"\r\n\r\n")
    lines = head.decode("latin-1").split("\r\n")
    method, path = lines[0].split(" ")[:2]
    headers = {}
    for line in lines[1:]:
        if ":" in line:
            k, v = line.split(":", 1)
            headers[k.strip().lower()] = v.strip()
    length = int(headers.get("content-length", "0"))
    body = rest
    while len(body) < length:
        chunk = conn.recv(4096)
        if not chunk:
            break
        body += chunk
    return method, path, headers, body[:length]


def respond(conn, method, path, headers, body):
    record(method, path, headers, body)
    if path == "/hello":
        payload = b'{"hello":"world","n":42}'
        head = (b"HTTP/1.1 200 OK\r\n"
                b"Content-Type: application/json\r\n"
                b"Content-Length: %d\r\n"
                b"X-Test: hello\r\n\r\n" % len(payload))
        conn.sendall(head + payload)
    elif path == "/echo":
        payload = (b'{"echo":' + body +
                   b',"method":"' +
                   method.encode() + b'"}')
        head = (b"HTTP/1.1 201 Created\r\n"
                b"Content-Type: application/json\r\n"
                b"X-Echo: yes\r\n"
                b"Content-Length: %d\r\n\r\n"
                % len(payload))
        conn.sendall(head + payload)
    elif path == "/chunked":
        conn.sendall(
            b"HTTP/1.1 200 OK\r\n"
            b"Content-Type: text/plain\r\n"
            b"Transfer-Encoding: chunked\r\n\r\n"
            b"7\r\nchunked\r\n"
            b"6\r\n-hello\r\n"
            b"0\r\nX-Trailer: t\r\n\r\n")
    elif path == "/status/404":
        payload = b"not here"
        head = (b"HTTP/1.1 404 Not Found\r\n"
                b"Content-Type: text/plain\r\n"
                b"Content-Length: %d\r\n\r\n"
                % len(payload))
        conn.sendall(head + payload)
    else:
        payload = b'{"method":"%s"}' % method.encode()
        head = (b"HTTP/1.1 200 OK\r\n"
                b"Content-Type: application/json\r\n"
                b"Content-Length: %d\r\n\r\n"
                % len(payload))
        conn.sendall(head + payload)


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
                c.settimeout(10)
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
                        "apiclient-cert.pem")
    key = os.path.join(ROOT, "build",
                       "apiclient-cert-key.pem")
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


# ---- guest driving (same shape as encode-test) ----


def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)

    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)

    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)

    def mouse_click():
        b.hmp("mouse_button 1")
        time.sleep(1.2)
        b.hmp("mouse_button 0")
        time.sleep(0.5)

    b.screendump = screendump
    b.mouse_move = mouse_move
    b.mouse_click = mouse_click
    b.find_cursor = lambda raw, w, h: ai.Boot.find_cursor(
        b, raw, w, h)
    b.mouse_to = lambda x, y: ai.Boot.mouse_to(b, x, y)


def open_apiclient(b):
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
        raise ApiFailure("launcher did not open")
    for _ in range(8):
        b.key("down", 0.4)
    b.key("right", 0.4)
    b.key("right", 0.4)
    b.key("ret", 1.0)
    b.wait_for("launcher: API Client", 20,
               "launcher picks API Client")
    b.wait_for("apiclient: opened", 20,
               "apiclient enter hook")


_KEYMAP = {
    " ": "spc", "-": "minus", ".": "dot", ",": "comma",
    ";": "semicolon", ":": "shift-semicolon",
    "(": "shift-9", ")": "shift-0", "{": "shift-bracket_left",
    "}": "shift-bracket_right", "[": "bracket_left",
    "]": "bracket_right", "=": "equal", "+": "shift-equal",
    "*": "shift-8", "/": "slash", '"': "shift-apostrophe",
    "'": "apostrophe", "_": "shift-minus",
    "<": "shift-comma", ">": "shift-dot",
    "#": "shift-3", "!": "shift-1", "%": "shift-5",
    "&": "shift-7", "|": "shift-backslash",
    "\\": "backslash", "?": "shift-slash",
    "@": "shift-2", "$": "shift-4", "^": "shift-6",
    "`": "grave_accent", "~": "shift-grave_accent",
}


def type_text(b, text, delay=0.14):
    for ch in text:
        if ch == "\n":
            b.key("ret", 0.35)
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


def win_rect(w, h):
    win_w = w * 78 // 100
    win_x = (w - win_w) // 2
    avail = h - 48 - 44
    win_h = avail * 72 // 100
    win_y = (avail - win_h) // 2
    return win_x, win_y, win_w, win_h


def set_url(b, url):
    # Focus is on the response pane after a send;
    # Tab wraps to the URL field. At start the URL
    # field already has focus.
    b.key("alt-c", 0.5)
    type_text(b, url)


def main():
    os.chdir(ROOT)
    threading.Thread(target=serve, args=(HTTP_PORT,),
                     daemon=True).start()
    ctx = make_cert()
    threading.Thread(target=serve,
                     args=(HTTPS_PORT, ctx),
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

    base = "http://10.0.2.2:%d" % HTTP_PORT
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_apiclient(b)
        check(b"guisess: session started for "
              b"app-apiclient.elf" in bytes(b.buf) and
              b"apiclient: isolated app started" in
              bytes(b.buf),
              "apiclient session started")
        b.wait_for("apiclient: loaded history=0 saved=0",
                   20, "empty stores loaded")

        # GET /hello: JSON response, pretty-printed.
        set_url(b, base + "/hello")
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: sent method=GET https=0 "
                   "status=200", 30, "GET sent")
        b.wait_for("apiclient: response status=200 "
                   "body=24 pretty=1", 20,
                   "JSON pretty response")
        b.wait_for("apiclient: history saved count=1 "
                   "dropped_secret=0 status=200", 20,
                   "history recorded")
        m, p, hdrs, body = seen_last()
        check(m == "GET" and p == "/hello",
              "server saw GET /hello")
        check(hdrs.get("host") ==
              "10.0.2.2:%d" % HTTP_PORT,
              "server saw Host with port")
        time.sleep(1.0)
        w, h, raw = b.screendump("apiclient-01-hello.ppm")
        bright = 0
        for yy in range(h):
            base_i = yy * w * 3
            for xx in range(w):
                i = base_i + xx * 3
                if raw[i] + raw[i + 1] + raw[i + 2] > 330:
                    bright += 1
        check(bright > 200,
              "response renders (%d bright px)" % bright)

        # POST /echo with JSON body + Authorization.
        b.key("alt-m", 0.5)  # GET -> POST
        b.wait_for("apiclient: method POST", 20,
                   "method POST")
        b.key("tab", 0.5)  # response -> URL
        set_url(b, base + "/echo")
        b.key("tab", 0.5)  # URL -> headers
        b.key("alt-c", 0.5)
        type_text(b, "Content-Type: application/json\n"
                     "Authorization: Bearer "
                     "test-secret-123")
        b.key("tab", 0.5)  # headers -> body
        type_text(b, '{"name":"neko"}')
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: sent method=POST https=0 "
                   "status=201", 30, "POST sent")
        b.wait_for("apiclient: history saved count=2 "
                   "dropped_secret=1 status=201", 20,
                   "history dropped the secret header")
        m, p, hdrs, body = seen_last()
        check(m == "POST" and p == "/echo",
              "server saw POST /echo")
        check(body == b'{"name":"neko"}',
              "server saw the JSON body byte-exact")
        check(hdrs.get("authorization") ==
              "Bearer test-secret-123",
              "server saw the Authorization header")
        check(hdrs.get("content-length") == "15",
              "server saw Content-Length 15")
        time.sleep(0.8)
        b.screendump("apiclient-02-echo.ppm")

        # Save this request by name (secret excluded).
        b.key("f6", 0.8)
        b.wait_for("apiclient: save name asked", 20,
                   "save name prompt")
        type_text(b, "echo-test")
        b.key("ret", 0.8)
        b.wait_for("apiclient: saved echo-test count=1 "
                   "dropped_secret=1 "
                   "secrets_included=0", 20,
                   "request saved without the secret")

        # Chunked response (method back to GET).
        for _ in range(6):
            b.key("alt-m", 0.4)
        b.wait_for("apiclient: method GET", 20,
                   "method back to GET")
        b.key("tab", 0.5)  # response -> URL
        set_url(b, base + "/chunked")
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: response status=200 "
                   "body=13 pretty=0", 30,
                   "chunked body decoded (13 bytes)")
        b.wait_for("apiclient: history saved count=3",
                   20, "history count 3")

        # 404 is shown as a response, not a failure.
        b.key("tab", 0.5)
        set_url(b, base + "/status/404")
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: sent method=GET https=0 "
                   "status=404", 30, "404 response")
        b.wait_for("apiclient: history saved count=4 "
                   "dropped_secret=1 status=404", 20,
                   "404 in history")

        # HTTPS twice: pin stored, then matched.
        b.key("tab", 0.5)
        set_url(b, "https://10.0.2.2:%d/hello"
                % HTTPS_PORT)
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: new certificate pin "
                   "saved", 40, "TOFU pin saved")
        b.wait_for("apiclient: response status=200 "
                   "body=24 pretty=1 truncated=0 pin=2",
                   20, "HTTPS response, new pin")
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: response status=200 "
                   "body=24 pretty=1 truncated=0 pin=1",
                   40, "HTTPS response, pin matched")
        b.wait_for("apiclient: history saved count=6",
                   20, "history count 6")
        time.sleep(0.8)
        b.screendump("apiclient-03-https.ppm")

        # Japanese input through the IME bridge into
        # the headers field, then clear it again.
        b.key("tab", 0.5)  # response -> URL
        b.key("tab", 0.5)  # URL -> headers
        b.key("alt-c", 0.5)
        b.key("f9", 0.8)
        type_text(b, "neko", delay=0.2)
        b.key("ret", 0.6)
        b.wait_for("ime: commit", 20, "IME commit")
        b.key("f9", 0.6)
        b.key("alt-c", 0.5)

        # Mouse: method button cycles GET -> POST,
        # response pane click focuses it, URL field
        # click focuses it.
        wx, wy, ww, wh = win_rect(w, h)
        b.mouse_to(wx + 8 + 46, wy + 32 + 8 + 14)
        b.mouse_click()
        b.wait_for("apiclient: method POST", 20,
                   "mouse click cycles the method")
        b.mouse_to(wx + 300, wy + 32 + 330)
        b.mouse_click()
        b.wait_for("apiclient: focus response", 20,
                   "mouse click focuses the response")
        b.mouse_to(wx + 300, wy + 32 + 22)
        b.mouse_click()
        b.wait_for("apiclient: focus field 0", 20,
                   "mouse click focuses the URL field")
        time.sleep(0.8)
        b.screendump("apiclient-04-mouse.ppm")

        # History list: load the second newest (the
        # first HTTPS GET), then delete the newest.
        b.key("alt-h", 0.8)
        b.wait_for("apiclient: list history count=6",
                   20, "history list opens")
        time.sleep(0.8)
        b.screendump("apiclient-05-history.ppm")
        b.key("down", 0.5)
        b.key("ret", 0.8)
        b.wait_for("apiclient: loaded history "
                   "method=GET status=200", 20,
                   "history entry loaded")
        b.key("alt-h", 0.8)
        b.wait_for("apiclient: list history count=6",
                   20, "history list again")
        b.key("alt-d", 0.6)
        b.wait_for("apiclient: history entry deleted",
                   20, "history entry deleted")
        b.key("esc", 0.8)

        # Saved list: load echo-test and re-send. The
        # Authorization header must be absent now.
        b.key("alt-l", 0.8)
        b.wait_for("apiclient: list saved count=1", 20,
                   "saved list opens")
        b.key("ret", 0.8)
        b.wait_for("apiclient: loaded saved "
                   "method=POST status=0", 20,
                   "saved request loaded")
        before = seen_count()
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: sent method=POST https=0 "
                   "status=201", 30, "re-sent saved POST")
        check(seen_count() == before + 1,
              "server saw the re-sent POST")
        m, p, hdrs, body = seen_last()
        check("authorization" not in hdrs,
              "re-sent request has no Authorization "
              "(it was never saved)")
        check(body == b'{"name":"neko"}',
              "re-sent body intact")
        b.wait_for("apiclient: history saved count=6 "
                   "dropped_secret=0 status=201", 20,
                   "history count back to 6")

        b.key("esc", 1.0)
        out = b.cmd_output("echo APICLIENT_ALIVE")
        check("APICLIENT_ALIVE" in out,
              "shell alive after Esc")
        b.cmd_output("sync")
    finally:
        b.stop()

    # Reboot: history (6) and saved (1) survive, and
    # the saved request loads with its URL and body.
    b = sg.Boot()
    attach_mouse(b)
    try:
        login(b)
        open_apiclient(b)
        b.wait_for("apiclient: loaded history=6 saved=1",
                   20, "stores survive the reboot")
        b.key("alt-l", 0.8)
        b.wait_for("apiclient: list saved count=1", 20,
                   "saved list after reboot")
        time.sleep(0.8)
        b.screendump("apiclient-06-reboot.ppm")
        b.key("ret", 0.8)
        b.wait_for("apiclient: loaded saved "
                   "method=POST status=0", 20,
                   "saved request loads after reboot")
        before = seen_count()
        b.key("alt-s", 0.5)
        b.wait_for("apiclient: sent method=POST https=0 "
                   "status=201", 30,
                   "saved request sends after reboot")
        check(seen_count() == before + 1,
              "server saw the post-reboot POST")
        b.key("esc", 1.0)
        out = b.cmd_output("echo APICLIENT_DONE")
        check("APICLIENT_DONE" in out,
              "shell alive at the end")
        print("APICLIENT TEST PASSED")
        return 0
    except (ApiFailure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("APICLIENT TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
