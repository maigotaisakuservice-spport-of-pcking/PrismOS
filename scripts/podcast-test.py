"""Podcast Player test (batch 46, 69/110).

Host HTTP server serves an RSS feed and a WAV
episode. The app subscribes, downloads, plays,
pauses (position saved), reopens and resumes
from the saved position.
"""
import importlib.util
import os
import sys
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
                       "test-disk-tagedit.img")
sg.LOG = os.path.join(ROOT, "build", "boot-podcast.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-tagedit.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-tagedit")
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

def open_app(b, downs, rights, name, opened):
    open_launcher(b)
    for _ in range(downs):
        b.key("down", 0.5)
    for _ in range(rights):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: " + name, 20,
               "launcher picks " + name)
    b.wait_for(opened, 20, "enter hook")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    # Some apps (Photos) keep Esc for their own list;
    # F1 switches straight to the terminal.
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def count_red(raw, w, h):
    n = 0
    for yy in range(h):
        base = yy * w * 3
        for xx in range(w):
            i = base + xx * 3
            if raw[i] > 180 and raw[i + 1] < 90 and \
                    raw[i + 2] < 90:
                n += 1
    return n
import socket
import struct
import threading

PORT = 18090

def make_wav():
    rate = 8000
    samples = bytes(128 + (60 if (i // 40) % 2 else -60)
                    for i in range(rate * 4))
    hdr = b"RIFF" + struct.pack("<I", 36 + len(samples))
    hdr += b"WAVEfmt " + struct.pack(
        "<IHHIIHH", 16, 1, 1, rate, rate, 1, 8)
    hdr += b"data" + struct.pack("<I", len(samples))
    return hdr + samples

EP = make_wav()
FEED = ("<?xml version=\"1.0\"?><rss><channel>"
        "<title>Prism Cast</title>"
        "<item><title>First Episode</title>"
        "<enclosure url=\"http://10.0.2.2:%d/ep1.wav\" "
        "type=\"audio/wav\"/></item>"
        "</channel></rss>" % PORT).encode()
REQUESTS = []

def serve():
    srv = socket.socket()
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind(("127.0.0.1", PORT))
    srv.listen(5)
    srv.settimeout(600)
    while True:
        try:
            conn, _ = srv.accept()
        except OSError:
            return
        try:
            data = b""
            while b"\r\n\r\n" not in data:
                chunk = conn.recv(4096)
                if not chunk:
                    break
                data += chunk
            path = data.split(b" ")[1].decode() \
                if len(data.split(b" ")) > 1 else "/"
            REQUESTS.append(path)
            body = FEED if path == "/feed.xml" else EP
            ctype = "application/rss+xml" \
                if path == "/feed.xml" else "audio/wav"
            head = ("HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
                    "Content-Length: %d\r\n"
                    "Connection: close\r\n\r\n"
                    % (ctype, len(body))).encode()
            conn.sendall(head + body)
        except OSError:
            pass
        finally:
            conn.close()

_orig_popen = sg.subprocess.Popen
def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        args = list(args) + [
            "-netdev", "user,id=net0",
            "-device", "e1000,netdev=net0",
            "-device", "sb16,audiodev=snd0",
            "-audiodev", "none,id=snd0"]
    return _orig_popen(args, **kw)
sg.subprocess.Popen = _popen

_KEYMAP = {
    " ": "spc", "-": "minus", ".": "dot", ",": "comma",
    ";": "semicolon", ":": "shift-semicolon",
    "/": "slash", "_": "shift-minus",
    "?": "shift-slash", "=": "equal",
    "&": "shift-7", "%": "shift-5",
}
def type_text(b, text):
    for ch in text:
        if ch in _KEYMAP:
            b.key(_KEYMAP[ch], 0.25)
        elif ch.isupper():
            b.key("shift-" + ch.lower(), 0.25)
        else:
            b.key(ch, 0.25)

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
        open_app(b, 15, 2, "Podcast Player",
                 "podcast: opened")
        b.wait_for("podcast: isolated app started", 30,
                   "guest running")
        type_text(b, "http://10.0.2.2:%d/feed.xml" % PORT)
        b.key("ret", 1.0)
        b.wait_for("podcast: feed loaded", 60, "feed fetched")
        b.wait_for("episodes 1 feed Prism Cast", 30,
                   "episode listed")
        print("ok: feed subscribed, 1 episode")
        b.key("ret", 1.0)
        b.wait_for("podcast: episode downloaded", 60,
                   "episode downloaded")
        print("ok: episode downloaded")
        b.key("ret", 1.0)
        b.wait_for("podcast: playing from 0", 30,
                   "playback started")
        time.sleep(1.5)
        b.key("spc", 1.0)
        b.wait_for("podcast: paused at", 30, "paused")
        import re
        log = open(os.path.join(
            ROOT, "build", "boot-podcast.log"),
            "rb").read().decode("utf-8", "replace")
        m = re.findall(r"podcast: paused at (\d+)", log)
        check(m and int(m[-1]) > 0,
              "position saved at %s samples"
              % (m[-1] if m else "?"))
        pos = int(m[-1])
        esc_to_terminal(b)
        open_app(b, 15, 2, "Podcast Player",
                 "podcast: opened")
        b.wait_for("episodes 1 feed Prism Cast", 30,
                   "feed restored")
        b.key("ret", 1.0)
        b.wait_for("podcast: playing from %d" % pos, 30,
                   "resumed from saved position")
        print("ok: resumed from saved position %d" % pos)
        esc_to_terminal(b)
        out = b.cmd_output("echo PODCAST_DONE")
        check("PODCAST_DONE" in out, "shell alive at the end")
        print("PODCAST TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("PODCAST TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("PODCAST TEST FAILED:", e)
        sys.exit(1)
