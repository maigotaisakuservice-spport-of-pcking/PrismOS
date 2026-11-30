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
 15. With all thirteen app sessions alive (suspended),
     the crash test runs again and still passes — one
     app's death does not disturb the others or the
     shell.

Usage: python3 scripts/appisolation-test.py
  (exit code 0 = passed; standard library only)
"""

import os
import pty
import select
import socket
import subprocess
import sys
import termios
import time
import tty

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "build", "prismos.iso")
LOG = os.path.join(ROOT, "build", "appisolation-test.log")
MON = os.path.join(ROOT, "build", "qemu-monitor-appisol.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-appisol")

QEMU = "qemu-system-x86_64"
ACCENT = (0x4C, 0xC2, 0xFF)  # default accent 0x4CC2FF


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


def main():
    os.makedirs(SHOT_DIR, exist_ok=True)
    if not os.path.exists(ISO):
        print("MISSING: ISO not found: %s" % ISO)
        return 1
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

        # 15. Back to the terminal; the thirteen sessions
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


if __name__ == "__main__":
    sys.exit(main())
