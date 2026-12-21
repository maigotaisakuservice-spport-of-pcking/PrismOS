#!/usr/bin/env python3
"""FTP Client test (110-app program batch 41, 52/110).

A real FTP server on the host (reached at 10.0.2.2
through QEMU user networking) requires login
alice/secret and serves hello.txt plus a docs
directory in passive mode. The test downloads
hello.txt, uploads a local aaa-up.txt, deletes
hello.txt on the server, and disconnects with
Ctrl+Q. The server proves USER/PASS/TYPE/PASV/LIST/
RETR/STOR/DELE really happened and that the uploaded
bytes match. The password must never reach the
serial log. Opened from the launcher (Down x12,
Right x3).
"""
import importlib.util
import os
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
sg.DISK = os.path.join(ROOT, "build", "test-disk-ftp.img")
sg.LOG = os.path.join(ROOT, "build", "boot-ftp.log")
sg.MON = os.path.join(ROOT, "build", "qemu-monitor-ftp.sock")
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

PORT = 12121
HELLO = b"Hello from the FTP server!\n" * 40
SEEN = {"user": None, "pass_ok": False, "type_i": False,
        "pasv": 0, "list": 0, "retr": [], "stor": {},
        "dele": [], "cwd": []}
SEEN_LOCK = threading.Lock()
FILES = {"hello.txt": HELLO}

def serve_one(conn):
    conn.settimeout(120)
    f = conn.makefile("rb")
    def send(line):
        conn.sendall((line + "\r\n").encode())
    send("220 Test FTP ready")
    data_listener = None
    while True:
        raw = f.readline()
        if not raw:
            return
        line = raw.decode("utf-8", "replace").strip()
        parts = line.split(" ", 1)
        cmd = parts[0].upper()
        arg = parts[1] if len(parts) > 1 else ""
        if cmd == "USER":
            with SEEN_LOCK:
                SEEN["user"] = arg
            send("331 Password required")
        elif cmd == "PASS":
            with SEEN_LOCK:
                SEEN["pass_ok"] = arg == "secret"
            send("230 Login successful")
        elif cmd == "TYPE":
            with SEEN_LOCK:
                SEEN["type_i"] = arg.upper() == "I"
            send("200 Type set to I")
        elif cmd == "PWD":
            send('257 "/" is the current directory')
        elif cmd == "PASV":
            if data_listener is not None:
                data_listener.close()
            data_listener = socket.socket(
                socket.AF_INET, socket.SOCK_STREAM)
            data_listener.setsockopt(
                socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            data_listener.bind(("127.0.0.1", 0))
            data_listener.listen(1)
            data_listener.settimeout(30)
            port = data_listener.getsockname()[1]
            with SEEN_LOCK:
                SEEN["pasv"] += 1
            send("227 Entering Passive Mode (10,0,2,2,%d,%d)"
                 % (port // 256, port % 256))
        elif cmd in ("LIST", "RETR", "STOR"):
            if data_listener is None:
                send("425 Use PASV first")
                continue
            send("150 Opening data connection")
            data, _ = data_listener.accept()
            data.settimeout(30)
            if cmd == "LIST":
                with SEEN_LOCK:
                    SEEN["list"] += 1
                    names = sorted(FILES.items(),
                               key=lambda kv: (kv[0] != "hello.txt", kv[0]))
                out = ""
                for name, content in names:
                    out += ("-rw-r--r-- 1 alice staff %d "
                            "Jan  1  2026 %s\r\n"
                            % (len(content), name))
                out += ("drwxr-xr-x 2 alice staff 4096 "
                        "Jan  1  2026 docs\r\n")
                data.sendall(out.encode())
            elif cmd == "RETR":
                with SEEN_LOCK:
                    SEEN["retr"].append(arg)
                    content = FILES.get(arg, b"")
                data.sendall(content)
            else:
                buf = b""
                while True:
                    chunk = data.recv(65536)
                    if not chunk:
                        break
                    buf += chunk
                with SEEN_LOCK:
                    SEEN["stor"][arg] = buf
                    FILES[arg] = buf
            data.close()
            data_listener.close()
            data_listener = None
            send("226 Transfer complete")
        elif cmd == "DELE":
            with SEEN_LOCK:
                SEEN["dele"].append(arg)
                FILES.pop(arg, None)
            send("250 Deleted")
        elif cmd == "CWD":
            with SEEN_LOCK:
                SEEN["cwd"].append(arg)
            send("250 Directory changed")
        elif cmd == "QUIT":
            send("221 Bye")
            return
        else:
            send("502 Not implemented")

def server_thread():
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(2)
    srv.settimeout(600)
    try:
        while True:
            conn, _ = srv.accept()
            try:
                serve_one(conn)
            except Exception as exc:
                print("ftp server: %r" % (exc,))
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
SHOT_DIR = os.path.join(ROOT, "build", "shots-ftp")
def attach_mouse(b):
    os.makedirs(SHOT_DIR, exist_ok=True)
    def screendump(name):
        path = os.path.join(SHOT_DIR, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    b.screendump = screendump
    def mouse_click():
        b.hmp("mouse_button 1"); time.sleep(1.2)
        b.hmp("mouse_button 0"); time.sleep(0.5)
    def mouse_move(dx, dy):
        b.hmp("mouse_move %d %d" % (dx, dy)); time.sleep(0.5)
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
    for _ in range(3):
        b.key("right", 0.7)
    b.key("ret", 1.0)
    b.wait_for("launcher: FTP Client", 20, "launcher picks FTP Client")
    b.wait_for("ftp: opened", 20, "enter hook")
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
        b.send("echo UPLOAD-CONTENT-789 > aaa-up.txt")
        time.sleep(1.0)
        open_app(b)
        b.wait_for("ftp: isolated app started", 30, "guest running")
        time.sleep(1.0)
        type_text(b, "10.0.2.2:12121")
        b.key("tab", 0.8)
        type_text(b, "alice")
        b.key("tab", 0.8)
        type_text(b, "secret")
        b.key("ret", 1.0)
        b.wait_for("ftp: listed rows=2", 60, "remote listed")
        b.wait_for("ftp: guest connected", 30, "connected")
        with SEEN_LOCK:
            check(SEEN["user"] == "alice", "server saw USER alice")
            check(SEEN["pass_ok"], "server saw correct PASS")
            check(SEEN["type_i"], "binary TYPE I requested")
            check(SEEN["pasv"] >= 1, "passive mode used")
        # First row is hello.txt: download it.
        b.key("ret", 1.0)
        b.wait_for("ftp: guest downloaded", 60, "downloaded")
        with SEEN_LOCK:
            check(SEEN["retr"] == ["hello.txt"],
                  "server saw RETR hello.txt: %r" % (SEEN["retr"],))
        # Tab to local files; aaa-up.txt sorts first.
        b.key("tab", 1.0)
        b.wait_for("ftp: local rows=", 30, "local listed")
        b.key("ret", 1.0)
        b.wait_for("ftp: guest uploaded", 60, "uploaded")
        with SEEN_LOCK:
            got = SEEN["stor"].get("aaa-up.txt", b"")
            check(b"UPLOAD-CONTENT-789" in got,
                  "server received upload bytes: %r" % (got[:60],))
        # Back to remote, delete hello.txt (first row).
        b.key("tab", 1.0)
        b.wait_for("ftp: listed rows=", 30, "remote relisted")
        b.key("d", 1.0)
        b.key("y", 1.0)
        b.wait_for("ftp: guest deleted", 60, "deleted")
        with SEEN_LOCK:
            check(SEEN["dele"] == ["hello.txt"],
                  "server saw DELE hello.txt: %r" % (SEEN["dele"],))
        b.key("ctrl-q", 1.0)
        b.wait_for("ftp: guest disconnected", 20, "disconnected")
        b._pump()
        seg = b.buf.decode("utf-8", "replace")
        check("secret" not in seg, "password never logged")
        b.key("esc", 1.0)
        out = b.cmd_output("cat hello.txt")
        check("Hello from the FTP server!" in out,
              "downloaded file content on disk")
        out = b.cmd_output("echo FTP_DONE")
        check("FTP_DONE" in out, "shell alive at the end")
        print("FTP TEST PASSED")
        return 0
    except (Failure, ai.Failure, sg.SettingsGuiTestFailure) as exc:
        print("FTP TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()
if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("FTP TEST FAILED:", e)
        sys.exit(1)
