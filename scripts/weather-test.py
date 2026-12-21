#!/usr/bin/env python3
"""Weather test (batch 55, 104/110). Fetches Open-Meteo-shaped JSON from a host mock server through the download delegation, checks parsed current conditions and 3-day forecast, place switching and saved settings."""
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
                       "test-disk-weather.img")
sg.LOG = os.path.join(ROOT, "build", "boot-weather.log")
sg.MON = os.path.join(ROOT, "build",
                      "qemu-monitor-weather.sock")
class Failure(Exception):
    pass
def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)

def attach_mouse(b):
    shot = os.path.join(ROOT, "build", "shots-weather")
    os.makedirs(shot, exist_ok=True)
    def screendump(name):
        path = os.path.join(shot, name)
        b.hmp("screendump %s" % path)
        time.sleep(0.3)
        return ai.read_ppm(path)
    def mouse_click(btn=1):
        b.hmp("mouse_button %d" % btn); time.sleep(1.2)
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

def open_app(b):
    open_launcher(b)
    for _ in range(20):
        b.key("down", 0.5)
    for _ in range(7):
        b.key("right", 0.5)
    b.key("ret", 1.0)
    b.wait_for("launcher: Weather", 20,
               "launcher picks Weather")
    b.wait_for("weather: opened", 20, "enter hook")
    b.wait_for("weather: isolated app started", 30,
               "guest running")

def esc_to_terminal(b):
    for _ in range(3):
        b.key("esc", 1.0)
        try:
            out = b.cmd_output("echo ESC_OK", timeout=15)
        except Exception:
            continue
        if "ESC_OK" in out:
            return
    b.key("f1", 1.0)
    out = b.cmd_output("echo ESC_OK", timeout=15)
    if "ESC_OK" in out:
        return
    raise Failure("Esc did not return to the terminal")

def bright_px(b, name):
    time.sleep(1.0)
    w, h, raw = b.screendump(name)
    bright = 0
    for yy in range(80, min(h, 650)):
        base = yy * w * 3
        for xx in range(80, min(w, 1150)):
            j = base + xx * 3
            if raw[j] + raw[j+1] + raw[j+2] > 330:
                bright += 1
    return bright

import socket
import threading
PORT = 18091
BODY = (b'{"latitude":35.68,"longitude":139.69,'
        b'"current":{"time":"2026-12-20T12:00",'
        b'"temperature_2m":8.4,'
        b'"relative_humidity_2m":55,'
        b'"weather_code":2,"wind_speed_10m":12.3},'
        b'"daily":{"weather_code":[2,61,0],'
        b'"temperature_2m_max":[11.2,9.8,13.0],'
        b'"temperature_2m_min":[3.1,5.4,2.9]}}')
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
            parts = data.split(b" ")
            REQUESTS.append(parts[1].decode()
                            if len(parts) > 1 else "/")
            head = ("HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: %d\r\n"
                    "Connection: close\r\n\r\n"
                    % len(BODY)).encode()
            conn.sendall(head + BODY)
        except OSError:
            pass
        finally:
            conn.close()
_orig_popen = sg.subprocess.Popen
def _popen(args, **kw):
    if args and "qemu" in str(args[0]):
        args = list(args) + [
            "-netdev", "user,id=net0",
            "-device", "e1000,netdev=net0"]
    return _orig_popen(args, **kw)
sg.subprocess.Popen = _popen
_KEYMAP = {" ": "spc", "-": "minus", ".": "dot",
           ",": "comma", ";": "semicolon",
           ":": "shift-semicolon", "/": "slash",
           "_": "shift-minus", "?": "shift-slash",
           "=": "equal", "&": "shift-7", "%": "shift-5"}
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
        open_app(b)
        b.wait_for(
            "weather: ready place Tokyo lat 356800 "
            "lon 1396900 valid 0",
            30, "weather app ready, no data yet")
        check(True, "starts without fabricated data")
        bright = bright_px(b, "weather-01.ppm")
        check(bright > 1000,
              "weather screen renders (%d px)" % bright)
        # Point the fetch URL at the host mock server.
        b.key("u", 0.8)
        b.wait_for("weather: url mode", 20, "url mode")
        type_text(b, "http://10.0.2.2:%d/weather.json"
                  % PORT)
        b.key("ret", 0.8)
        b.wait_for("weather: url set", 20, "url saved")
        b.key("f", 0.8)
        b.wait_for(
            "weather: fetched place Tokyo lat 356800 "
            "lon 1396900 valid 1 temp10 84 code 2 "
            "humidity 55 wind10 123 days 3 max0 112 "
            "min0 31 code0 2",
            60, "mock weather fetched and parsed")
        check(True, "current and 3-day forecast parsed")
        check(REQUESTS and
              REQUESTS[-1] == "/weather.json",
              "host server saw the fetch: %r" % REQUESTS)
        bright = bright_px(b, "weather-02.ppm")
        check(bright > 1000,
              "forecast renders (%d px)" % bright)
        # Switch place to Osaka.
        b.key("right", 0.8)
        b.wait_for(
            "weather: place place Osaka lat 346900 "
            "lon 1355000 valid 1",
            20, "place switched to Osaka")
        check(True, "place switching works")
        esc_to_terminal(b)
        out = b.cmd_output("cat weather.txt")
        check("346900" in out and "1355000" in out,
              "place saved in weather.txt")
        check("10.0.2.2" in out, "url override saved")
        out = b.cmd_output("cat weather.json")
        check("temperature_2m" in out,
              "fetched JSON saved as cache")
        out = b.cmd_output("echo WEATHER_DONE")
        check("WEATHER_DONE" in out, "shell alive")
        print("WEATHER TEST PASSED")
        return 0
    except (Failure, ai.Failure,
            sg.SettingsGuiTestFailure) as exc:
        print("WEATHER TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()

if __name__ == "__main__":
    try:
        sys.exit(main())
    except (sg.SettingsGuiTestFailure, Failure) as e:
        print("WEATHER TEST FAILED:", e)
        sys.exit(1)
