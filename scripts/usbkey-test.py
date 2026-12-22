#!/usr/bin/env python3
"""USB Key Manager test (110-app program batch 40).

Real USB mass storage (UHCI, block device 1) with a
FAT16 medium, across reboots (enumeration is boot-time
only, so the medium is swapped between boots):

  1. register the medium from the app (wrong admin PIN
     refused first, then the right PIN); the key file
     is verified on the host image and the registry on
     disk holds no secret
  2. alt mode: screen lock opens with the key alone
     (empty Enter) and with the PIN alone
  3. require mode: the recovery code is read off the
     shell overlay screenshot (3x5 dot glyphs)
  4. guest login refused while require mode is on
  5. login with PIN + key accepted
  6. login with a different medium: recovery prompt,
     wrong code refused
  7. login with no medium: the recovery code unlocks
     and turns the mode off (no lockout)
  8. alt again, key unlock works, revoke, then the
     same medium no longer unlocks; re-registering
     the same medium is refused (no overwrite)
  9. a non-FAT16 medium cannot be registered
 10. guest session refused by the app (admin only)
"""
import importlib.util
import os
import pty
import re
import socket
import struct
import subprocess
import sys
import termios
import time
import tty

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
ISO = os.path.join(ROOT, "build", "prismos.iso")
DISK = os.path.join(ROOT, "build", "test-disk-usbkey.img")
USB_A = os.path.join(ROOT, "build", "usbkey-medium-a.img")
USB_B = os.path.join(ROOT, "build", "usbkey-medium-b.img")
USB_C = os.path.join(ROOT, "build", "usbkey-medium-c.img")
LOG = os.path.join(ROOT, "build", "boot-usbkey.log")
MON = os.path.join(ROOT, "build", "qemu-monitor-usbkey.sock")
SHOT_DIR = os.path.join(ROOT, "build", "shots-usbkey")
QEMU = "qemu-system-x86_64"


class Failure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise Failure(what)
    print("ok:", what)


def make_fat16_image(path):
    """MBR + one FAT16 partition (type 0x06), 16 MiB."""
    part_lba = 2048
    part_sectors = 32768
    fat_sectors = 128
    img = bytearray((part_lba + part_sectors) * 512)
    # MBR partition entry.
    e = 446
    img[e] = 0x00
    img[e + 4] = 0x06
    struct.pack_into("<I", img, e + 8, part_lba)
    struct.pack_into("<I", img, e + 12, part_sectors)
    img[510] = 0x55
    img[511] = 0xAA
    # BPB.
    b = part_lba * 512
    img[b:b + 3] = b"\xeb\x3c\x90"
    img[b + 3:b + 11] = b"PRISM   "
    struct.pack_into("<H", img, b + 11, 512)   # bytes/sector
    img[b + 13] = 1                            # sectors/cluster
    struct.pack_into("<H", img, b + 14, 1)     # reserved
    img[b + 16] = 2                            # FATs
    struct.pack_into("<H", img, b + 17, 512)   # root entries
    struct.pack_into("<H", img, b + 19, 0)     # total16
    img[b + 21] = 0xF8                         # media
    struct.pack_into("<H", img, b + 22, fat_sectors)
    struct.pack_into("<H", img, b + 24, 63)    # sectors/track
    struct.pack_into("<H", img, b + 26, 255)   # heads
    struct.pack_into("<I", img, b + 28, part_lba)
    struct.pack_into("<I", img, b + 32, part_sectors)
    img[b + 36] = 0x80
    img[b + 38] = 0x29
    struct.pack_into("<I", img, b + 39, 0x50524953)
    img[b + 43:b + 54] = b"PRISMKEY   "
    img[b + 54:b + 62] = b"FAT16   "
    img[b + 510] = 0x55
    img[b + 511] = 0xAA
    # Both FATs: reserved entries.
    for i in range(2):
        f = (part_lba + 1 + i * fat_sectors) * 512
        struct.pack_into("<H", img, f, 0xFFF8)
        struct.pack_into("<H", img, f + 2, 0xFFFF)
    with open(path, "wb") as fh:
        fh.write(img)


def read_medium_key(path):
    """Parse the FAT16 root dir on the host; return the
    PRISMKEY.BIN contents or None."""
    with open(path, "rb") as fh:
        img = fh.read()
    part_lba = struct.unpack_from("<I", img, 446 + 8)[0]
    b = part_lba * 512
    reserved = struct.unpack_from("<H", img, b + 14)[0]
    nfats = img[b + 16]
    root_entries = struct.unpack_from("<H", img, b + 17)[0]
    fat_sectors = struct.unpack_from("<H", img, b + 22)[0]
    root_lba = part_lba + reserved + nfats * fat_sectors
    data_lba = root_lba + root_entries * 32 // 512
    for i in range(root_entries):
        off = root_lba * 512 + i * 32
        name = img[off:off + 11]
        if name[0] == 0x00:
            break
        if name == b"PRISMKEYBIN":
            cluster = struct.unpack_from("<H", img, off + 26)[0]
            size = struct.unpack_from("<I", img, off + 28)[0]
            start = (data_lba + (cluster - 2)) * 512
            return img[start:start + size]
    return None


class Boot:
    def __init__(self, usb_image=None):
        self.buf = bytearray()
        self.pos = 0
        self.log_file = open(LOG, "wb")
        master_fd, slave_fd = pty.openpty()
        tty.setraw(slave_fd)
        attrs = termios.tcgetattr(slave_fd)
        attrs[3] &= ~(termios.ECHO | termios.ICANON)
        termios.tcsetattr(slave_fd, termios.TCSANOW, attrs)
        self.master_fd = master_fd
        if os.path.exists(MON):
            os.unlink(MON)
        args = [QEMU, "-cdrom", ISO,
                "-drive",
                "file=%s,format=raw,if=ide,index=0,media=disk"
                % DISK,
                "-boot", "order=d", "-m", "256M",
                "-serial", "stdio",
                "-monitor", "unix:%s,server,nowait" % MON,
                "-display", "vnc=:13",
                "-no-reboot"]
        if usb_image:
            args += ["-device", "piix3-usb-uhci",
                     "-drive",
                     "file=%s,format=raw,if=none,id=usb0"
                     % usb_image,
                     "-device", "usb-storage,drive=usb0"]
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
                s.connect(MON)
                self.mon = s
                break
            except OSError:
                time.sleep(0.2)
        if self.mon is None:
            raise Failure("monitor socket not available")

    def _pump(self):
        import select
        r, _, _ = select.select([self.master_fd], [], [], 0.2)
        if not r:
            return
        try:
            data = os.read(self.master_fd, 65536)
        except OSError:
            data = b""
        if data:
            self.buf += data
            self.log_file.write(data)
            self.log_file.flush()

    def wait_for(self, needle, timeout, what=""):
        target = needle.encode()
        deadline = time.time() + timeout
        while time.time() < deadline:
            idx = self.buf.find(target, self.pos)
            if idx >= 0:
                self.pos = idx + len(target)
                return
            self._pump()
        raise Failure(
            "MISSING: %s not seen in %d s (expected %r); "
            "tail: %r" % (what or needle, timeout, needle,
                          bytes(self.buf[-400:])))

    def send(self, text):
        os.write(self.master_fd, (text + "\n").encode())
        time.sleep(0.3)

    def cmd_output(self, cmd, timeout=20):
        self.send(cmd)
        self.wait_for(cmd, timeout, "echo of %s" % cmd)
        start = self.pos
        self.wait_for("prismos> ", timeout,
                      "prompt after %s" % cmd)
        return bytes(self.buf[start:self.pos - 9]).decode(
            "utf-8", "replace")

    def hmp(self, cmd):
        self.mon.sendall((cmd + "\n").encode("ascii"))
        time.sleep(0.1)
        try:
            self.mon.recv(4096)
        except socket.timeout:
            pass

    def key(self, name, delay=0.35):
        self.hmp("sendkey %s" % name)
        time.sleep(delay)

    def type_gui(self, text):
        for ch in text:
            self.key("spc" if ch == " " else ch, 0.18)

    def screendump(self, name):
        os.makedirs(SHOT_DIR, exist_ok=True)
        path = os.path.join(SHOT_DIR, name)
        self.hmp("screendump %s" % path)
        time.sleep(0.4)
        return ai.read_ppm(path)

    def mouse_move(self, dx, dy):
        self.hmp("mouse_move %d %d" % (dx, dy))
        time.sleep(0.5)

    def mouse_click(self):
        self.hmp("mouse_button 1")
        time.sleep(1.2)
        self.hmp("mouse_button 0")
        time.sleep(0.5)

    def find_cursor(self, raw, w, h):
        return ai.Boot.find_cursor(self, raw, w, h)

    def mouse_to(self, x, y):
        return ai.Boot.mouse_to(self, x, y)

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
        os.close(self.master_fd)
        self.log_file.close()


def login_admin(b, expect_usb=False):
    b.wait_for("User (blank = admin, or guest): ", 40,
               "user prompt")
    b.send("")
    b.wait_for("PIN: ", 20, "PIN prompt")
    b.send("1234")
    if expect_usb:
        b.wait_for("USB key accepted.", 20,
                   "USB key accepted at login")
    b.wait_for("Welcome to PrismOS.", 30, "admin login")
    b.wait_for("desktop: ready", 20, "desktop ready")
    time.sleep(1.0)


def open_launcher(b):
    for _ in range(3):
        b.mouse_to(550, 776)
        b.mouse_click()
        try:
            b.wait_for("launcher: opened", 8, "launcher opens")
            time.sleep(0.8)
            return
        except Failure:
            continue
    raise Failure("launcher did not open")


def open_app(b):
    open_launcher(b)
    for _ in range(11):
        b.key("down", 0.5)
    for _ in range(5):
        b.key("right", 0.6)
    b.key("ret", 1.0)
    b.wait_for("launcher: USB Key Manager", 20,
               "launcher picks USB Key Manager")
    b.wait_for("usbkey: opened", 20, "enter hook")
    time.sleep(1.0)


def lock_screen(b):
    open_launcher(b)
    # Grid rows grow with the app count (138 items /
    # 6 cols = 23 rows); sweep past the last row to
    # focus the footer power button.
    for _ in range(24):
        b.key("down", 0.12)
    b.key("ret", 0.5)   # power menu (first item = lock)
    b.key("ret", 0.8)
    b.wait_for("desktop: locked", 20, "screen locked")


def pin_overlay(b, pin="1234"):
    b.wait_for("usbkey: admin PIN requested", 20,
               "PIN overlay requested")
    time.sleep(0.8)
    b.type_gui(pin)
    b.key("ret", 0.8)


GLYPHS = {
    "0": ("111", "101", "101", "101", "111"),
    "1": ("010", "110", "010", "010", "111"),
    "2": ("111", "001", "111", "100", "111"),
    "3": ("111", "001", "111", "001", "111"),
    "4": ("101", "101", "111", "001", "001"),
    "5": ("111", "100", "111", "001", "111"),
    "6": ("111", "100", "111", "101", "111"),
    "7": ("111", "001", "010", "010", "010"),
    "8": ("111", "101", "111", "101", "111"),
    "9": ("111", "101", "111", "001", "111"),
    "a": ("010", "101", "111", "101", "101"),
    "b": ("110", "101", "110", "101", "110"),
    "c": ("011", "100", "100", "100", "011"),
    "d": ("110", "101", "101", "101", "110"),
    "e": ("111", "100", "110", "100", "111"),
    "f": ("111", "100", "110", "100", "100"),
    "-": ("000", "000", "111", "000", "000"),
}


def read_recovery_code(b):
    """Read the 3x5 dot glyphs off the overlay panel.
    Panel is 560x260 centred; glyphs start at
    (panel_x + 90, panel_y + 110), 20 px per char,
    5 px per dot."""
    w, h, raw = b.screendump("usbkey-recovery.ppm")
    px = (w - 560) // 2
    py = (h - 260) // 2
    gx = px + 90
    gy = py + 110
    code = ""
    for i in range(19):
        rows = []
        for row in range(5):
            line = ""
            for col in range(3):
                x = gx + i * 20 + col * 5 + 2
                y = gy + row * 5 + 2
                o = (y * w + x) * 3
                bright = raw[o] + raw[o + 1] + raw[o + 2]
                line += "1" if bright > 600 else "0"
            rows.append(line)
        rows = tuple(rows)
        for ch, pat in GLYPHS.items():
            if pat == rows:
                code += ch
                break
        else:
            raise Failure(
                "recovery glyph %d unreadable: %r"
                % (i, rows))
    check(re.fullmatch(r"[0-9a-f]{4}(-[0-9a-f]{4}){3}",
                       code) is not None,
          "recovery code read from overlay: %s" % code)
    return code


def main():
    os.chdir(ROOT)
    with open(DISK, "wb") as fh:
        fh.truncate(64 * 1024 * 1024)
    make_fat16_image(USB_A)
    make_fat16_image(USB_B)
    with open(USB_C, "wb") as fh:
        fh.truncate(16 * 1024 * 1024)

    # 1. Install + PINs (no USB medium).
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
        b.send("user add bob")
        b.wait_for("New PIN: ", 20, "new user PIN")
        b.send("5678")
        b.wait_for("Confirm PIN: ", 20, "confirm")
        b.send("5678")
        b.wait_for("User added: bob", 20, "user added")
        b.cmd_output("sync")
        print("ok: installed with admin PIN and a user")
    finally:
        b.stop()

    # 2. Register medium A, alt mode, lock tests,
    #    require mode + recovery code capture.
    b = Boot(USB_A)
    try:
        b.wait_for("storage registered as block device 1",
                   40, "USB storage registered")
        login_admin(b)
        open_app(b)
        b.wait_for("usbkey: keys=0 mode=0 medium=2", 20,
                   "FAT16 medium without key file")
        b.screendump("usbkey-01-empty.ppm")
        b.key("r", 0.6)
        b.type_gui("mainkey")
        b.key("ret", 0.8)
        pin_overlay(b, "0000")
        b.wait_for("usbkey: admin PIN rejected", 20,
                   "wrong admin PIN refused")
        print("ok: wrong admin PIN refused at register")
        b.type_gui("1234")
        b.key("ret", 0.8)
        b.wait_for("usbkey: registered ", 20, "registered")
        print("ok: key registered on medium A")
        time.sleep(0.8)
        b.screendump("usbkey-02-registered.ppm")
        # alt mode.
        b.key("m", 0.6)
        b.key("y", 0.8)
        pin_overlay(b)
        b.wait_for("usbkey: mode alt", 20, "alt mode on")
        print("ok: alt mode enabled")
        b.key("esc", 1.0)
        out = b.cmd_output("cat .usbkeys")
        check("mode alt" in out,
              "registry has mode alt: %r" % out[:120])
        check("mainkey" in out, "registry has the label")
        b.cmd_output("sync")
        # Lock: key alone (empty Enter), then PIN alone.
        lock_screen(b)
        b.key("ret", 1.0)
        b.wait_for("desktop: unlocked (usb key)", 20,
                   "key alone unlocks in alt mode")
        print("ok: alt mode key-alone unlock")
        lock_screen(b)
        b.type_gui("1234")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlocked", 20,
                   "PIN alone unlocks in alt mode")
        print("ok: alt mode PIN-alone unlock")
        # require mode + recovery code.
        open_app(b)
        b.key("m", 0.6)
        b.key("y", 0.8)
        pin_overlay(b)
        b.wait_for("usbkey: mode require", 20,
                   "require mode on")
        b.wait_for("usbkey: recovery code shown", 20,
                   "recovery overlay")
        time.sleep(0.8)
        code = read_recovery_code(b)
        b.key("ret", 0.8)
        b.wait_for("usbkey: recovery code dismissed", 20,
                   "recovery overlay dismissed")
        b.key("esc", 1.0)
        b.cmd_output("sync")
        print("ok: require mode enabled, code captured")
    finally:
        b.stop()

    # Host-side: key file on A, secret not in registry.
    medium = read_medium_key(USB_A)
    check(medium is not None and
          medium.startswith(b"PRISM-USB-KEY 1\n"),
          "PRISMKEY.BIN present on medium A")
    m = re.search(rb"secret ([0-9a-f]{64})", medium)
    check(m is not None, "medium holds a 32-byte secret")
    secret_hex = m.group(1).decode()

    # 3. Guest login refused in require mode.
    b = Boot(USB_A)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("guest")
        b.wait_for("Guest login is disabled while a USB "
                   "key is required.", 20,
                   "guest refused in require mode")
        print("ok: guest login refused in require mode")
    finally:
        b.stop()

    # 4. Login PIN + key accepted; registry has no secret.
    b = Boot(USB_A)
    try:
        login_admin(b, expect_usb=True)
        print("ok: login with PIN + key")
        out = b.cmd_output("cat .usbkeys")
        check("mode require" in out, "mode require persisted")
        check(secret_hex not in out,
              "registry does not contain the secret")
        # Lock screen: PIN + key.
        lock_screen(b)
        b.type_gui("1234")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlocked (pin+usb key)", 20,
                   "PIN+key unlock")
        print("ok: require mode PIN+key unlock")
        b.cmd_output("sync")
    finally:
        b.stop()

    # 5. Different medium: recovery prompt, wrong code.
    b = Boot(USB_B)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("")
        b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("USB key required but not found.", 20,
                   "key required message")
        b.wait_for("Recovery code: ", 20, "recovery prompt")
        b.send("0000-0000-0000-0000")
        b.wait_for("USB key check failed. Halting.", 20,
                   "wrong recovery code refused")
        print("ok: different medium + wrong code refused")
    finally:
        b.stop()

    # 6. No medium: recovery code unlocks, mode off.
    b = Boot()
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("")
        b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("Recovery code: ", 20, "recovery prompt")
        b.send(code)
        b.wait_for("Recovery code accepted. USB key mode "
                   "is now off.", 20, "recovery accepted")
        b.wait_for("Welcome to PrismOS.", 30, "login after "
                   "recovery")
        print("ok: recovery code unlocks without the key")
        out = b.cmd_output("cat .usbkeys")
        check("mode off" in out,
              "mode turned off after recovery")
        b.cmd_output("sync")
    finally:
        b.stop()

    # 7. Alt again -> key unlock -> revoke -> refused;
    #    re-register same medium refused.
    b = Boot(USB_A)
    try:
        login_admin(b)
        open_app(b)
        b.key("m", 0.6)
        b.key("y", 0.8)
        pin_overlay(b)
        b.wait_for("usbkey: mode alt", 20, "alt again")
        b.key("esc", 1.0)
        lock_screen(b)
        b.key("ret", 1.0)
        b.wait_for("desktop: unlocked (usb key)", 20,
                   "key unlocks before revoke")
        print("ok: key unlocks before revoke")
        open_app(b)
        b.key("d", 0.6)
        b.key("y", 0.8)
        pin_overlay(b)
        b.wait_for("usbkey: revoked ", 20, "revoked")
        print("ok: key revoked")
        b.key("esc", 1.0)
        lock_screen(b)
        b.key("ret", 1.0)
        b.wait_for("desktop: unlock failed", 20,
                   "revoked key refused")
        print("ok: revoked key no longer unlocks")
        b.type_gui("1234")
        b.key("ret", 0.8)
        b.wait_for("desktop: unlocked", 20,
                   "PIN still unlocks after revoke")
        # Same medium still has a key file: no overwrite.
        open_app(b)
        b.key("r", 0.6)
        b.type_gui("again")
        b.key("ret", 0.8)
        pin_overlay(b)
        b.wait_for("usbkey: register failed", 20,
                   "overwrite refused")
        print("ok: existing key file not overwritten")
        b.key("esc", 1.0)
        b.cmd_output("sync")
    finally:
        b.stop()

    # 8. Non-FAT16 medium cannot be registered.
    b = Boot(USB_C)
    try:
        login_admin(b)
        open_app(b)
        b.wait_for("usbkey: keys=0 mode=0 medium=1", 20,
                   "non-FAT16 medium reported")
        b.key("r", 0.6)
        b.type_gui("nope")
        b.key("ret", 0.8)
        pin_overlay(b)
        b.wait_for("usbkey: register failed", 20,
                   "non-FAT16 register refused")
        print("ok: non-FAT16 medium refused, not formatted")
        b.key("esc", 1.0)
    finally:
        b.stop()

    # 9. Guest session: app refuses (admin only).
    b = Boot(USB_A)
    try:
        b.wait_for("User (blank = admin, or guest): ", 40,
                   "user prompt")
        b.send("guest")
        b.wait_for("Welcome, guest.", 30, "guest login")
        time.sleep(1.0)
        open_app(b)
        b.wait_for("usbkey: denied (not admin)", 20,
                   "guest refused by app")
        print("ok: guest refused (admin only)")
        b.screendump("usbkey-03-guest-denied.ppm")
        b.key("esc", 1.0)
        out = b.cmd_output("echo USBKEY_DONE")
        check("USBKEY_DONE" in out, "shell alive at the end")
        print("USBKEY TEST PASSED")
        return 0
    finally:
        b.stop()


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Failure as exc:
        print("USBKEY TEST FAILED: %s" % exc)
        sys.exit(1)
