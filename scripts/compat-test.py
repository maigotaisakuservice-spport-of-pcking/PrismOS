#!/usr/bin/env python3
"""PrismOS compat test (phase 16).

Boots the ISO in QEMU (no disk) and checks the compat layer
end to end, with the real guest apps:

  * `compat list` shows the 4 built-in guest apps.
  * `compat calls` shows the supported call table.
  * `compat info hello.elf` shows the ELF header info.
  * `run hello.elf` prints the greeting and exits with code 0.
  * `run calc.elf` prints "sum 1..100 = 5050" and "7! = 5040".
  * `run cat.elf about.txt` prints the file; with no argument
    it prints the usage and exits 1; with a missing file it
    says so and exits 1.
  * `run unsup.elf` proves an unknown call returns -38
    (ENOSYS) instead of a fake success.
  * `run README.txt` / `run missing.elf` fail honestly.
  * `run gui-pe.exe` (27H2 stage 3) opens a real window:
    the paint is pixel-checked, a key press and a click
    change the drawing, and 'Q' exits through WM_CLOSE
    with code 0. `run evilgui-pe.exe` crashes inside its
    WndProc during WM_CREATE and is contained.
  * `run gui2-pe.exe` (27H2 stage 4) uses child windows
    and host controls: typing into an EDIT, clicking a
    BUTTON updates a STATIC through WM_COMMAND, a
    checkbox toggles, and a MessageBox is dismissed.
    `run evilgui2-pe.exe` crashes inside WM_COMMAND and
    is contained.
  * `run gui3-pe.exe` (27H2 stage 5) uses a menu bar,
    a LISTBOX and the common file dialog: a menu command
    is reported, a listbox selection round-trips through
    LBN_SELCHANGE, and GetOpenFileNameA returns the
    picked path. `run evilgui3-pe.exe` crashes inside a
    menu command handler and is contained.
  * `run gui4-pe.exe` (27H2 stage 6) opens two
    overlapping top-level windows (the front one wins
    the overlap, the exposed one repaints when the
    front one is destroyed), reports WM_KEYDOWN and
    WM_KEYUP, switches the pointer to an I-beam through
    LoadCursorA/SetCursor (a bogus id is rejected),
    draws text with a 28px bold and a 12px regular font
    (CreateFontA + SelectObject), reports LBN_DBLCLK
    for a listbox double-click, and walks a two-level
    submenu to a leaf command. `run evilgui4-pe.exe`
    crashes inside WM_KEYUP and is contained.
  * `run gui5-pe.exe` (27H2 stage 7) round-trips the
    clipboard text, receives WM_TIMER and a TIMERPROC
    callback, moves a window with MoveWindow (the
    exposed window repaints), lowers it with
    SetWindowPos(HWND_BOTTOM) so the back window wins
    the overlap again, and reads back two lines typed
    into a multiline EDIT. `run evilgui5-pe.exe`
    crashes inside a TIMERPROC and is contained.
  * `run gui6-pe.exe` (27H2 stage 8) drives a
    SCROLLBAR control through SetScrollRange /
    SetScrollPos and the dialog helpers
    (GetDlgItem, SetDlgItemTextA, GetDlgItemInt and
    friends), receives WM_HSCROLL / WM_VSCROLL for
    arrow clicks and a thumb drag (answering with
    SetScrollPos like a real app), and has its BUTTON
    disabled with EnableWindow (dimmed, clicks
    ignored) and re-enabled. `run evilgui6-pe.exe`
    crashes inside WM_HSCROLL and is contained.
  * `run gui7-pe.exe` (27H2 stage 9) opens a modal
    dialog from an in-memory template with
    DialogBoxParamA (EDIT / STATIC / LISTBOX /
    BUTTON items): WM_INITDIALOG fills the EDIT and
    the LISTBOX, a listbox click reports
    LBN_SELCHANGE, typing lands in the dialog EDIT,
    and OK ends the dialog with EndDialog(42) whose
    value the caller checks. It then exercises the
    EDIT messages (EM_GETLINECOUNT / EM_SETSEL /
    EM_GETSEL / EM_REPLACESEL) on a multiline EDIT
    and opens the same template modeless with
    CreateDialogParamA (EndDialog refuses it).
    `run evilgui7-pe.exe` crashes inside its DlgProc
    on a modal WM_COMMAND and is contained.
  * `run gui8-pe.exe` (27H2 stage 10) drives a
    COMBOBOX: items are added with CB_ADDSTRING, the
    drop-down opens from the button (CBN_DROPDOWN),
    a click in the list selects with CBN_SELCHANGE,
    typing in the edit part fires CBN_EDITCHANGE,
    Tab / Shift+Tab move focus between two EDITs and
    a BUTTON (verified by where typing lands), Enter
    clicks the focused button, and a template dialog
    with a DROPDOWNLIST combo is driven by Tab,
    arrow keys and list clicks, closed by Enter
    through the default button (EndDialog 9) and
    reopened and closed by Esc (IDCANCEL, EndDialog
    2). `run evilgui8-pe.exe` crashes inside a
    CBN_SELCHANGE handler and is contained.
  * `run gui9-pe.exe` (27H2 stage 11) creates three
    files under g9/, opens the multi-select Open
    dialog (OFN_ALLOWMULTISELECT) where the test
    marks two files and confirms (the guest parses
    the "dir NUL name NUL name NUL NUL" result and
    reports it), then opens the Save dialog with
    OFN_OVERWRITEPROMPT and answers the overwrite
    prompt No (back to the dialog) and then Yes.
    It verifies the EDIT messages in-process
    (EM_GETMODIFY rules, EM_UNDO, EM_GETLINE),
    reports typing through EN_CHANGE, extends the
    selection with Shift+Left and replaces it by
    typing, and masks the EDIT with
    EM_SETPASSWORDCHAR while GetWindowTextA keeps
    returning the real text.
  * `run gui10-pe.exe` (27H2 stage 12) verifies the
    LISTBOX / COMBOBOX find messages and item data
    in-process, round-trips CF_UNICODETEXT through
    the clipboard (and reads it back as CF_TEXT),
    draws underlined text with CreateFontA, and
    lets the test watch the dotted focus rectangle
    move from a button to an EDIT with Tab.
  * `run gui11-pe.exe` (27H2 stage 13) verifies the
    small combo/listbox messages in-process
    (CB_GETITEMHEIGHT, LB_GETITEMHEIGHT,
    CB_GETDROPPEDCONTROLRECT), then lets the test
    drive the menu mnemonics (Alt+F opens a menu, a
    letter key runs an item), walk an 8-level
    submenu chain (the 9th level refuses to open),
    and watch Esc close one popup level at a time
    and the mnemonic underlines on the bar and in
    the popup.
  * `run gui12-pe.exe` (27H2 stage 14) opens a
    modal dialog from a DLGTEMPLATEEX template
    with an owner-draw LISTBOX: the guest answers
    WM_MEASUREITEM (row height 28) and
    WM_DRAWITEM (per-item colours in rcItem,
    checked on the surface), the test clicks the
    third item to end the dialog, and the guest
    then verifies the synthesized italic shear
    itself with GetPixel before exiting cleanly.
  * `run evilgui9-pe.exe` crashes inside a
    WM_DRAWITEM callback; only that guest dies.
  * `run gui13-pe.exe` (27H2 stage 15) round-trips
    a CF_DIB through the clipboard in-process,
    then works an owner-draw menu: the guest
    answers WM_MEASUREITEM (CtlType ODT_MENU) and
    WM_DRAWITEM for a bar item and popup items
    (checked state, measured row height, colours
    on the surface), runs a command from the
    popup, and repeats the draw checks for a
    TrackPopupMenu popup before exiting cleanly.
  * `run evilgui10-pe.exe` crashes inside a menu
    WM_DRAWITEM callback; only that guest dies.

Usage: python3 scripts/compat-test.py
  (exit code 0 = passed; standard library only)
"""

import os
import pty
import select
import signal
import subprocess
import sys
import termios
import time
import tty

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "build", "prismos.iso")
LOG = os.path.join(ROOT, "build", "boot-compat.log")
DEBUG_LOG = os.path.join(ROOT, "build", "qemu-debug-compat.log")

QEMU = "qemu-system-x86_64"


class CompatTestFailure(Exception):
    pass


class Boot:
    def __init__(self):
        self.buf = bytearray()
        self.pos = 0
        self.log_file = open(LOG, "wb")
        master_fd, slave_fd = pty.openpty()
        tty.setraw(slave_fd)
        attrs = termios.tcgetattr(slave_fd)
        attrs[3] &= ~(termios.ECHO | termios.ICANON)
        termios.tcsetattr(slave_fd, termios.TCSANOW, attrs)
        self.master_fd = master_fd
        self.mon_path = os.path.join(ROOT, "build",
                                     "qemu-monitor-compat.sock")
        if os.path.exists(self.mon_path):
            os.unlink(self.mon_path)
        args = [QEMU, "-cdrom", ISO,
                "-m", "256M", "-serial", "stdio",
                "-monitor", "unix:%s,server,nowait" % self.mon_path,
                "-display", "vnc=:12", "-no-reboot",
                "-nic", "user,model=e1000",
                "-d", "cpu_reset,int", "-D", DEBUG_LOG]
        self.proc = subprocess.Popen(args, stdin=slave_fd, stdout=slave_fd,
                                     stderr=subprocess.DEVNULL, cwd=ROOT,
                                     close_fds=True)
        os.close(slave_fd)
        import socket as _socket
        self.mon = _socket.socket(_socket.AF_UNIX, _socket.SOCK_STREAM)
        for _ in range(50):
            try:
                self.mon.connect(self.mon_path)
                break
            except (FileNotFoundError, ConnectionRefusedError):
                time.sleep(0.2)
        else:
            raise CompatTestFailure("monitor socket not ready")
        self.mon.settimeout(2)
        self.mon.recv(4096)

    def hmp(self, cmd):
        self.mon.sendall((cmd + "\n").encode())
        time.sleep(0.4)
        try:
            self.mon.recv(4096)
        except Exception:
            pass

    def screendump(self, path):
        self.hmp("screendump %s" % path)
        time.sleep(0.5)
        with open(path, "rb") as f:
            data = f.read()
        rest = data[3:]
        parts = []
        i = 0
        while len(parts) < 3:
            while i < len(rest) and rest[i:i + 1].isspace():
                i += 1
            j = i
            while j < len(rest) and not rest[j:j + 1].isspace():
                j += 1
            parts.append(int(rest[i:j]))
            i = j
        i += 1
        return parts[0], parts[1], rest[i:]

    def pump(self, timeout):
        deadline = time.monotonic() + timeout
        while True:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return
            r, _, _ = select.select([self.master_fd], [], [], remaining)
            if not r:
                return
            try:
                chunk = os.read(self.master_fd, 4096)
            except OSError:
                return
            if not chunk:
                return
            self.buf.extend(chunk)
            self.log_file.write(chunk)
            self.log_file.flush()
            return

    def wait_for(self, needle, timeout, what):
        needle_b = needle.encode("utf-8", "replace")
        deadline = time.monotonic() + timeout
        while True:
            idx = self.buf.find(needle_b, self.pos)
            if idx >= 0:
                self.pos = idx + len(needle_b)
                return
            if self.proc.poll() is not None:
                raise CompatTestFailure(
                    "QEMU exited (code %s) while waiting for %s"
                    % (self.proc.returncode, what))
            if time.monotonic() > deadline:
                raise CompatTestFailure(
                    "timeout waiting for %s (%r)" % (what, needle))
            self.pump(0.5)

    def send(self, text):
        os.write(self.master_fd, (text + "\r").encode("utf-8"))

    def stop(self):
        if self.proc.poll() is None:
            self.proc.send_signal(signal.SIGTERM)
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait(timeout=5)
        os.close(self.master_fd)
        self.log_file.close()


def main():
    if not os.path.exists(ISO):
        print("MISSING: ISO not found: %s" % ISO)
        return 1
    failures = []
    b = Boot()
    try:
        b.wait_for("prismos> ", 30, "shell prompt")
        print("ok: shell prompt")

        b.send("compat list")
        for name in ("hello.elf", "calc.elf", "cat.elf", "unsup.elf",
                     "evil.elf", "loop.elf", "maindyn.elf", "cp.elf",
                     "wc.elf", "gfxdemo.elf", "netdemo.elf",
                     "hello-pe.exe", "hello2-pe.exe",
                     "hello3-pe.exe", "crt-pe.exe",
                     "evilcrt-pe.exe", "mingw-pe.exe",
                     "ucrt-pe.exe", "evildyn-pe.exe",
                     "ucrt-mingw-pe.exe", "thr-pe.exe",
                     "evildead-pe.exe", "mingw-thread-pe.exe",
                     "gui-pe.exe",
                     "evilgui-pe.exe", "gui2-pe.exe",
                     "evilgui2-pe.exe", "gui3-pe.exe",
                     "evilgui3-pe.exe", "gui4-pe.exe",
                     "evilgui4-pe.exe", "gui5-pe.exe",
                     "evilgui5-pe.exe", "gui6-pe.exe",
                     "evilgui6-pe.exe", "gui7-pe.exe",
                     "evilgui7-pe.exe", "gui8-pe.exe",
                     "evilgui8-pe.exe", "gui9-pe.exe",
                     "gui10-pe.exe", "gui11-pe.exe",
                     "gui12-pe.exe", "evilgui9-pe.exe",
                     "gui13-pe.exe", "evilgui10-pe.exe",
                     "gui14-pe.exe",
                     "dllhost-pe.exe",
                     "dlldyn-pe.exe", "seh-pe.exe",
                     "evilseh-pe.exe",
                     "evildllhost-pe.exe",
                     "brokendllhost-pe.exe",
                     "wrapdllhost-pe.exe",
                     "hugedllhost-pe.exe", "cpp-pe.exe",
                     "hello.macho", "Hello.app"):
            b.wait_for(name, 20, "compat list shows %s" % name)
        print("ok: compat list shows the 57 guest apps")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("compat calls")
        b.wait_for("0  exit", 20, "calls table exit")
        b.wait_for("7  getpid", 20, "calls table getpid")
        b.wait_for("8  lseek", 20, "calls table lseek")
        b.wait_for("-38 (ENOSYS", 20, "calls table ENOSYS note")
        print("ok: compat calls shows the call table")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("compat info hello.elf")
        b.wait_for("ELF 64-bit x86-64, type EXEC, entry 0x400000",
                   20, "compat info header")
        b.wait_for("segments: 1", 20, "compat info segments")
        print("ok: compat info hello.elf")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run hello.elf")
        b.wait_for("Hello from the guest app!", 20, "guest greeting")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "hello exit code 0")
        print("ok: run hello.elf")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run calc.elf")
        b.wait_for("sum 1..100 = 5050", 20, "calc sum")
        b.wait_for("7! = 5040", 20, "calc factorial")
        b.wait_for("compat: calc.elf exited with code 0.", 20,
                   "calc exit code 0")
        print("ok: run calc.elf")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run cat.elf about.txt")
        b.wait_for("PrismOS is built to be customized anywhere", 20,
                   "cat reads about.txt")
        b.wait_for("compat: cat.elf exited with code 0.", 20,
                   "cat exit code 0")
        print("ok: run cat.elf about.txt")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run cat.elf")
        b.wait_for("usage: cat <file>", 20, "cat usage")
        b.wait_for("compat: cat.elf exited with code 1.", 20,
                   "cat usage exit code 1")
        print("ok: run cat.elf with no argument")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run cat.elf nope.txt")
        b.wait_for("cat: cannot open file", 20, "cat missing file")
        b.wait_for("compat: cat.elf exited with code 1.", 20,
                   "cat missing exit code 1")
        print("ok: run cat.elf nope.txt")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run unsup.elf")
        b.wait_for("compat: syscall 999 is not supported (ENOSYS).", 20,
                   "unsupported call logged")
        b.wait_for("ok: unsupported syscall returned -38", 20,
                   "guest saw ENOSYS")
        b.wait_for("compat: unsup.elf exited with code 0.", 20,
                   "unsup exit code 0")
        print("ok: run unsup.elf (ENOSYS is honest)")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run README.txt")
        b.wait_for("not an ELF file", 20, "README is not an executable")
        print("ok: run README.txt fails honestly")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run missing.elf")
        b.wait_for("No such file", 20, "missing file")
        print("ok: run missing.elf fails honestly")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- サンドボックスの検証 ---
        # 悪意ゲスト: カーネルのメモリを読もうとしてフォルトで
        # 死ぬこと。ゲストだけが終わり、シェルが応答すること。
        b.send("run evil.elf")
        b.wait_for("evil guest: touching kernel memory now", 20,
                   "evil guest started")
        b.wait_for("[sandbox] guest fault", 20,
                   "sandbox caught the fault")
        b.wait_for("guest killed, kernel alive", 20,
                   "guest killed by sandbox")
        b.wait_for("run: evil.elf: guest killed (fault, sandbox)", 20,
                   "evil run reported as killed")
        print("ok: run evil.elf killed by sandbox fault")
        b.wait_for("prismos> ", 20, "shell prompt")

        # フォルトの後も互換レイヤーが普通に使えること。
        b.send("run hello.elf")
        b.wait_for("Hello from the guest app!", 20,
                   "hello still works after evil")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "hello exit code 0 after evil")
        print("ok: compat layer still works after a killed guest")
        b.wait_for("prismos> ", 20, "shell prompt")

        # 暴走ゲスト: ウォッチドッグ (約 5 秒) が止めること。
        b.send("run loop.elf")
        b.wait_for("loop guest: spinning forever", 20,
                   "loop guest started")
        b.wait_for("run: loop.elf: guest killed (time limit, sandbox)",
                   30, "watchdog killed the loop guest")
        print("ok: run loop.elf killed by watchdog")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("ls")
        b.wait_for("libguest.so", 20, "libguest.so exists as a file")
        print("ok: libguest.so is in the file system")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 動的リンクの検証 ---
        # libguest.so の .init_array が先に走り (ライブラリの
        # 初期化)、本体が PLT/GOT 経由で関数とデータを
        # 使えること。
        b.send("run maindyn.elf")
        b.wait_for("libguest.so: init ran", 20,
                   "library init array ran")
        b.wait_for("dyn link ok: sum and counter match", 20,
                   "dynamic guest used the library")
        b.wait_for("compat: maindyn.elf exited with code 0.", 20,
                   "maindyn exit code 0")
        print("ok: run maindyn.elf (dynamic linking)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 実用ゲスト (cp / wc) ---
        # cp: about.txt (103 バイト) を copy.txt へ写し、
        # lseek(SEEK_END) で大きさを照合して報告する。
        b.send("run cp.elf about.txt copy.txt")
        b.wait_for("cp: ok 103 bytes", 20, "cp copied about.txt")
        b.wait_for("compat: cp.elf exited with code 0.", 20,
                   "cp exit code 0")
        print("ok: run cp.elf about.txt copy.txt")
        b.wait_for("prismos> ", 20, "shell prompt")

        # 写した中身が本物であることを cat で確かめる。
        b.send("run cat.elf copy.txt")
        b.wait_for("theme, wallpaper, taskbar and Dock", 20,
                   "copied content matches")
        b.wait_for("compat: cat.elf exited with code 0.", 20,
                   "cat copy exit code 0")
        print("ok: copied file content verified")
        b.wait_for("prismos> ", 20, "shell prompt")

        # wc: about.txt は 2 行 14 語 103 バイト。
        b.send("run wc.elf about.txt")
        b.wait_for("wc: 2 14 103", 20, "wc counts about.txt")
        b.wait_for("compat: wc.elf exited with code 0.", 20,
                   "wc exit code 0")
        print("ok: run wc.elf about.txt")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- グラフィクスゲスト (gfxdemo) ---
        # 窓への描画が全部成功し、画面に赤い箱が出る。
        b.send("run gfxdemo.elf")
        b.wait_for("gfxdemo: done", 20, "gfxdemo finished")
        b.wait_for("compat: gfxdemo.elf exited with code 0.", 20,
                   "gfxdemo exit code 0")
        print("ok: run gfxdemo.elf (graphics calls)")
        b.wait_for("prismos> ", 20, "shell prompt")
        shot = os.path.join(ROOT, "build", "shots", "compat-gfx.ppm")
        os.makedirs(os.path.dirname(shot), exist_ok=True)
        w, h, raw = b.screendump(shot)

        def px(x, y):
            k = (y * w + x) * 3
            return raw[k], raw[k + 1], raw[k + 2]

        # 窓は画面中央 (外寸 656x512、内側は +8/+24)。
        wx = (w - 656) // 2
        wy = (h - 512) // 2
        red = px(wx + 8 + 50, wy + 24 + 50)
        if not (abs(red[0] - 0xC0) <= 8 and abs(red[1] - 0x39) <= 8
                and abs(red[2] - 0x2B) <= 8):
            raise CompatTestFailure(
                "guest window red box not on screen: %r" % (red,))
        print("ok: guest graphics window visible on screen")
        blue = px(wx + 8 + 300, wy + 24 + 50)
        if not (abs(blue[0] - 0x24) <= 8 and abs(blue[1] - 0x71) <= 8
                and abs(blue[2] - 0xA3) <= 8):
            raise CompatTestFailure(
                "guest window blue box not on screen: %r" % (blue,))
        print("ok: guest graphics second box visible")

        # --- ネットワークゲスト (netdemo) ---
        # ホスト側サーバー (10.0.2.2:8730) が受けて返す。
        import socket as _socket
        import threading as _threading
        received = []

        def serve_once():
            srv = _socket.socket(_socket.AF_INET, _socket.SOCK_STREAM)
            srv.setsockopt(_socket.SOL_SOCKET, _socket.SO_REUSEADDR, 1)
            srv.bind(("127.0.0.1", 8730))
            srv.listen(1)
            srv.settimeout(60)
            try:
                conn, _ = srv.accept()
                conn.settimeout(10)
                data = b""
                while not data.endswith(b"\n"):
                    chunk = conn.recv(1024)
                    if not chunk:
                        break
                    data += chunk
                received.append(data)
                conn.sendall(b"pong from host\n")
                conn.close()
            except Exception as exc:  # noqa: BLE001
                received.append(b"ERROR: %r" % (exc,))
            finally:
                srv.close()

        th = _threading.Thread(target=serve_once, daemon=True)
        th.start()
        b.send("run netdemo.elf")
        b.wait_for("pong from host", 30, "netdemo got the reply")
        b.wait_for("netdemo: done", 20, "netdemo finished")
        b.wait_for("compat: netdemo.elf exited with code 0.", 20,
                   "netdemo exit code 0")
        th.join(timeout=10)
        if received != [b"ping from guest\n"]:
            raise CompatTestFailure(
                "host server received %r" % (received,))
        print("ok: run netdemo.elf (TCP connect/send/recv)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- PE ゲスト (hello-pe.exe) ---
        # KERNEL32 のコンソール系サブセットで標準出力へ
        # 書き、about.txt を読み、終了コード 7 で終わる。
        b.send("run hello-pe.exe")
        b.wait_for("Hello from PE guest!", 20, "PE guest greeting")
        b.wait_for("PrismOS is built", 20,
                   "PE guest read about.txt via Win32")
        b.wait_for("compat: hello-pe.exe exited with code 7.", 20,
                   "PE guest exit code 7")
        print("ok: run hello-pe.exe (PE loader + Win32 subset)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- PE ゲスト第 2 弾 (hello2-pe.exe) ---
        # 拡大した KERNEL32 サブセット (モジュール名 / 時刻 /
        # 環境変数 / 検索 / ファイル属性など) を使い、終了
        # コード 11 で終わる。失敗時は 21 以降の終了コード。
        b.send("run hello2-pe.exe")
        b.wait_for("hello2-pe.exe", 20, "PE2 module name printed")
        for line in ("ver ok", "time ok", "env ok", "cwd ok",
                     "name ok", "sysinfo ok", "disk ok", "find ok",
                     "fmt ok", "W2", "str ok", "file ok"):
            b.wait_for(line, 20, "PE2 check: %s" % line)
        b.wait_for("compat: hello2-pe.exe exited with code 11.", 20,
                   "PE2 guest exit code 11")
        print("ok: run hello2-pe.exe (widened Win32 subset)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- PE ゲスト第 3 弾 (hello3-pe.exe、互換トラック C1) ---
        # ローダー基盤: 最小 TEB (gs 相対、スタック予約 1 MB の
        # 反映)、TLS テンプレート複写と _tls_index の解決、
        # PEB、フリーリスト方式ヒープの解放・再利用・ReAlloc を
        # 使い、終了コード 13 で終わる。失敗時は 41 以降。
        b.send("run hello3-pe.exe")
        for line in ("pe3: up", "teb ok", "tls ok", "peb ok",
                     "heap ok"):
            b.wait_for(line, 20, "PE3 check: %s" % line)
        b.wait_for("compat: hello3-pe.exe exited with code 13.", 20,
                   "PE3 guest exit code 13")
        print("ok: run hello3-pe.exe (loader foundation C1)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- PE ゲスト第 4 弾 (crt-pe.exe、互換トラック C2) ---
        # TLS コールバックがエントリ前に 2 つ呼ばれ (出力の
        # 順序で確認)、__getmainargs / _initterm_e /
        # _initterm の起動列、msvcrt の printf / malloc /
        # stdio 往復、atexit + exit(23) を使う。失敗時は
        # 41 以降の終了コード。
        b.send("run crt-pe.exe")
        for line in ("tls cb1", "tls cb2", "crt: up",
                     "crt printf 42 ok", "sse ok",
                     "crt main done", "atexit ok"):
            b.wait_for(line, 20, "CRT check: %s" % line)
        b.wait_for("compat: crt-pe.exe exited with code 23.", 20,
                   "CRT guest exit code 23")
        print("ok: run crt-pe.exe (msvcrt + startup sequence C2)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 PE ゲスト (evilcrt-pe.exe、段階 C2) ---
        # TLS コールバックの中でアドレス 0 へ書く。起動列の
        # 中でもゲストだけが終わり、層は生き残ること。
        b.send("run evilcrt-pe.exe")
        b.wait_for("run: evilcrt-pe.exe: guest killed "
                   "(fault, sandbox)", 20,
                   "evil CRT guest killed in TLS callback")
        print("ok: run evilcrt-pe.exe killed inside TLS callback")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the TLS crash")
        print("ok: compat layer alive after the TLS crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 実 MinGW ゲスト (mingw-pe.exe、段階 C2) ---
        # 実物の MinGW クロスコンパイラでビルドした
        # コンソールプログラムをそのまま動かす。CRT の
        # 起動列 (mainCRTStartup) が走り、printf / malloc /
        # ファイル入出力 / atexit が連携すること。main の
        # 戻り値 7 が終了コードになる。
        b.send("run mingw-pe.exe")
        for line in ("hello from mingw: argc=1",
                     "argv[0]=mingw-pe.exe",
                     "malloc: heap-ok (7)",
                     "read back: file-line 42",
                     "main done 3.50 1234567",
                     "atexit: cleanup ran"):
            b.wait_for(line, 20, "MinGW check: %s" % line)
        b.wait_for("compat: mingw-pe.exe exited with code 7.", 20,
                   "MinGW guest exit code 7")
        print("ok: run mingw-pe.exe (real MinGW binary on PrismOS)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- PE ゲスト第 6 弾 (ucrt-pe.exe、互換トラック C3) ---
        # api-ms-win-crt-* の分割インポートと UCRT 風の
        # 起動列 (__p___argc 等の実体への書き込み、
        # _initialize_narrow_environment)、VCRUNTIME140
        # の memcpy とセキュリティクッキー照合、
        # __stdio_common_vfprintf、LoadLibrary /
        # GetProcAddress 経由の呼び出しがインポート
        # 経由と一致することを使う。成功時は exit(29)、
        # 失敗時は 61 以降の終了コード。
        b.send("run ucrt-pe.exe")
        for line in ("ucrt: up", "ucrt stdio 42 ok",
                     "ucrt main done", "ucrt atexit ok"):
            b.wait_for(line, 20, "UCRT check: %s" % line)
        b.wait_for("compat: ucrt-pe.exe exited with code 29.", 20,
                   "UCRT guest exit code 29")
        print("ok: run ucrt-pe.exe (UCRT forwarding + dynamic "
              "resolution C3)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 PE ゲスト (evildyn-pe.exe、段階 C3) ---
        # 未対応 DLL 名の LoadLibraryA、実在しない関数名
        # や序数の GetProcAddress、壊れたハンドルが
        # 全て NULL + エラーで可視に失敗することを
        # ゲスト自身が検証し、正常終了する。
        b.send("run evildyn-pe.exe")
        for line in ("evildyn: up",
                     "evildyn: all rejected as expected"):
            b.wait_for(line, 20, "evildyn check: %s" % line)
        b.wait_for("compat: evildyn-pe.exe exited with code 0.",
                   20, "evildyn guest exit code 0")
        print("ok: run evildyn-pe.exe (dynamic resolution "
              "failures are visible)")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after evildyn")
        print("ok: compat layer alive after evildyn")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 実 UCRT ゲスト (ucrt-mingw-pe.exe、段階 C3) ---
        # 実物の MinGW クロスコンパイラで UCRT リンク
        # (-lucrt) したバイナリをそのまま動かす。
        # api-ms-win-crt-* の分割インポート (69 件) が
        # C2 の CRT 実装へ振り分けられ、CRT 起動列が
        # 通ること。LoadLibraryA("ucrtbase.dll") +
        # GetProcAddress("strlen") の動的解決も使う。
        # main の戻り値 7 が終了コードになる。
        b.send("run ucrt-mingw-pe.exe")
        for line in ("hello from ucrt: argc=1",
                     "argv[0]=ucrt-mingw-pe.exe",
                     "malloc: heap-ok (7)",
                     "read back: file-line 42",
                     "dynamic strlen: 10",
                     "main done 3.50 1234567",
                     "atexit: cleanup ran"):
            b.wait_for(line, 20, "UCRT MinGW check: %s" % line)
        b.wait_for("compat: ucrt-mingw-pe.exe exited with "
                   "code 7.", 20, "UCRT MinGW guest exit code 7")
        print("ok: run ucrt-mingw-pe.exe (real UCRT binary "
              "on PrismOS)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- PE ゲスト第 8 弾 (thr-pe.exe、互換トラック C4) ---
        # ワーカー 2 本が CriticalSection 越しに共有
        # カウンタを 100 回ずつ加算し (合計 200)、TLS の
        # 値がスレッドごとに分かれることをゲスト自身が
        # 検証する。ワーカー 1 はワーカー 2 の完了
        # イベントを実際に待ちで受け取る。
        b.send("run thr-pe.exe")
        for line in ("thr: up", "thr: counter and TLS ok"):
            b.wait_for(line, 20, "thread check: %s" % line)
        b.wait_for("compat: thr-pe.exe exited with code 0.",
                   20, "thread guest exit code 0")
        print("ok: run thr-pe.exe (cooperative threads + "
              "synchronization C4)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 PE ゲスト (evildead-pe.exe、段階 C4) ---
        # 誰も立てないイベントを無期限に待つ。スケジューラ
        # の行き詰まり検出でゲストだけが終わり、層は
        # 生き残ること。
        b.send("run evildead-pe.exe")
        b.wait_for("evildead: waiting forever", 20,
                   "evildead guest waits forever")
        b.wait_for("run: evildead-pe.exe: guest killed "
                   "(thread deadlock, sandbox)", 20,
                   "evildead guest killed by deadlock detection")
        print("ok: run evildead-pe.exe contained by "
              "deadlock detection")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after evildead")
        print("ok: compat layer alive after evildead")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 実 MinGW スレッドゲスト (mingw-thread-pe.exe) ---
        # 実物の MinGW クロスコンパイラでビルドした
        # スレッド使用プログラム: CreateThread /
        # CriticalSection / TLS / WaitForMultipleObjects
        # を使い、ワーカー 2 本がカウンタを 250 回ずつ
        # 加算する (合計 500)。main の戻り値 5 が
        # 終了コードになる。
        b.send("run mingw-thread-pe.exe")
        for line in ("mingw thread: up",
                     "counter=500 exits=101,102 tls=a0",
                     "mingw thread: ok"):
            b.wait_for(line, 20, "MinGW thread check: %s" % line)
        b.wait_for("compat: mingw-thread-pe.exe exited with "
                   "code 5.", 20, "MinGW thread guest exit code 5")
        print("ok: run mingw-thread-pe.exe (real MinGW "
              "threaded binary on PrismOS)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 実ファイル DLL (dllhost-pe.exe、段階 C5) ---
        # EXE と同一フォルダの plug.dll を静的インポート
        # で読み、DllMain の実行・関数呼び出し・静的
        # 変数の保持・データエクスポートを照合する。
        b.send("run dllhost-pe.exe")
        for line in ("dllhost: add=42 bump=101,102 "
                     "attach=77 magic=20730",
                     "dllhost: OK"):
            b.wait_for(line, 20, "DLL check: %s" % line)
        b.wait_for("compat: dllhost-pe.exe exited with "
                   "code 11.", 20, "DLL guest exit code 11")
        print("ok: run dllhost-pe.exe (real bundled DLL)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- LoadLibrary の実ファイル経路 (dlldyn) ---
        b.send("run dlldyn-pe.exe")
        for line in ("dlldyn: load=set",
                     "dlldyn: add=42 bump=101 magic=20730 "
                     "missing=null err=127",
                     "dlldyn: bad=null bad2=null none=null "
                     "err=126",
                     "dlldyn: modulehandle=same",
                     "dlldyn: after-free=null",
                     "dlldyn: OK"):
            b.wait_for(line, 20, "dlldyn check: %s" % line)
        b.wait_for("compat: dlldyn-pe.exe exited with "
                   "code 22.", 20, "dlldyn exit code 22")
        print("ok: run dlldyn-pe.exe (LoadLibrary on a "
              "real file)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- SEH (seh-pe.exe、段階 C5) ---
        # __try1 のフィルタが例外コードを見て、
        # __except1 のブロックへ制御が移り、継続する。
        b.send("run seh-pe.exe")
        for line in ("seh: filter code=0xc0000005",
                     "seh: caught av",
                     "seh: after av r=5",
                     "seh: filter code=0xc0000094",
                     "seh: caught div",
                     "seh: final r=7"):
            b.wait_for(line, 20, "SEH check: %s" % line)
        b.wait_for("compat: seh-pe.exe exited with "
                   "code 7.", 20, "SEH guest exit code 7")
        print("ok: run seh-pe.exe (__try/__except works)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 未処理例外の封じ込め (evilseh-pe.exe) ---
        # フィルタが継続探索を返すので未処理になり、
        # ゲストだけが終わる。
        b.send("run evilseh-pe.exe")
        b.wait_for("evilseh: filter says search", 20,
                   "evilseh filter ran")
        b.wait_for("run: evilseh-pe.exe: guest killed "
                   "(fault, sandbox)", 20,
                   "evilseh killed as unhandled")
        print("ok: run evilseh-pe.exe killed (unhandled "
              "exception contained)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- DllMain のフォルト (evildllhost-pe.exe) ---
        # 起動列 (DllMain の ATTACH) の中で NULL へ
        # 書く。ゲストだけが終わり、層は生き残る。
        b.send("run evildllhost-pe.exe")
        b.wait_for("run: evildllhost-pe.exe: guest killed "
                   "(fault, sandbox)", 20,
                   "evildllhost killed in DllMain")
        print("ok: run evildllhost-pe.exe killed in "
              "DllMain (contained)")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.",
                   20, "compat still works after evildllhost")
        print("ok: compat layer alive after evildllhost")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 壊れた DLL (brokendllhost-pe.exe) ---
        # .reloc のページ RVA が範囲外。読み込みが
        # 可視に失敗し、層は壊れない。
        b.send("run brokendllhost-pe.exe")
        b.wait_for("cannot load bundled DLL brokendll.dll",
                   20, "brokendll refused visibly")
        print("ok: run brokendllhost-pe.exe refused "
              "(broken relocation)")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.",
                   20, "compat still works after brokendll")
        print("ok: compat layer alive after brokendll")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 桁あふれする再配置 (wrapdllhost-pe.exe) ---
        # .reloc が第 1 ブロック大きさ 8・第 2 ブロック
        # 大きさ 0xFFFFFFF8。旧検査は 32 ビット加算の
        # 桁あふれで第 2 ブロックを通し、無限ループした。
        # 読み込みが可視に失敗し、層は壊れない。
        b.send("run wrapdllhost-pe.exe")
        b.wait_for("cannot load bundled DLL wrapdll.dll",
                   20, "wrapdll refused visibly")
        print("ok: run wrapdllhost-pe.exe refused "
              "(wraparound relocation)")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.",
                   20, "compat still works after wrapdll")
        print("ok: compat layer alive after wrapdll")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 巨大な再配置 (hugedllhost-pe.exe) ---
        # 先頭ブロックの大きさ 0x80000000、ディレクトリの
        # 大きさ 0xFFFFFFFF。旧検査は通るがブロックは
        # ファイルをはみ出し、項目の読み取りが範囲外に
        # 出た。読み込みが可視に失敗し、層は壊れない。
        b.send("run hugedllhost-pe.exe")
        b.wait_for("cannot load bundled DLL hugedll.dll",
                   20, "hugedll refused visibly")
        print("ok: run hugedllhost-pe.exe refused "
              "(oversized relocation)")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.",
                   20, "compat still works after hugedll")
        print("ok: compat layer alive after hugedll")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- C++ 例外の試行 (cpp-pe.exe、段階 C5) ---
        # libgcc の _Unwind が RtlLookupFunctionEntry /
        # RtlVirtualUnwind で throw / catch できるか。
        b.send("run cpp-pe.exe")
        b.wait_for("cpp: caught 42", 30, "cpp catch")
        b.wait_for("cpp: done got=42", 20, "cpp done")
        b.wait_for("compat: cpp-pe.exe exited with "
                   "code 3.", 20, "cpp exit code 3")
        print("ok: run cpp-pe.exe (C++ throw/catch)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- GUI な PE ゲスト (gui-pe.exe、27H2 段階 3) ---
        # 窓を作って描き、キーとクリックで描画が変わり、
        # 'Q' で WM_CLOSE の経路を通って正常終了する。
        b.send("run gui-pe.exe")
        b.wait_for("gui-pe: window up", 20, "GUI PE window created")
        shot_gui = os.path.join(ROOT, "build", "shots",
                                "compat-gui.ppm")
        # ゲスト窓サーフェスは画面中央 (外寸 656x512、内側は
        # +8/+24)。gui-pe の窓はクライアント (40,30) 400x300。
        fw0, fh0, _raw0 = b.screendump(shot_gui)
        surf_x = (fw0 - 656) // 2 + 8
        surf_y = (fh0 - 512) // 2 + 24

        def gui_px(cx, cy):
            w2, h2, raw2 = b.screendump(shot_gui)
            k = ((surf_y + cy) * w2 + (surf_x + cx)) * 3
            return raw2[k], raw2[k + 1], raw2[k + 2]

        def wait_gui_pixel(cx, cy, rgb, timeout, what):
            deadline = time.monotonic() + timeout
            while True:
                got = gui_px(cx, cy)
                if all(abs(got[i] - rgb[i]) <= 10
                       for i in range(3)):
                    return
                if time.monotonic() > deadline:
                    raise CompatTestFailure(
                        "%s: client pixel (%d,%d) is %r, want %r"
                        % (what, cx, cy, got, rgb))
                time.sleep(0.3)

        # 初期描画: 全面が赤 (カウンタ 0)、Rectangle が緑、
        # Ellipse が白。
        wait_gui_pixel(240, 180, (0xC0, 0x39, 0x2B), 15,
                       "GUI PE initial red fill")
        print("ok: gui-pe.exe window painted red")
        wait_gui_pixel(300, 110, (0x27, 0xAE, 0x60), 10,
                       "GUI PE green rectangle")
        print("ok: gui-pe.exe rectangle painted green")
        wait_gui_pixel(140, 210, (0xFF, 0xFF, 0xFF), 10,
                       "GUI PE white ellipse")
        print("ok: gui-pe.exe ellipse painted white")
        # "GUI PE OK" の文字 (黒) が (20,20) 付近にある。
        dark = 0
        w2, h2, raw2 = b.screendump(shot_gui)
        for yy in range(surf_y + 50, surf_y + 82):
            for xx in range(surf_x + 60, surf_x + 204):
                k = (yy * w2 + xx) * 3
                if raw2[k] < 60 and raw2[k + 1] < 60 \
                        and raw2[k + 2] < 60:
                    dark += 1
        if dark < 20:
            raise CompatTestFailure(
                "GUI PE text not drawn (dark pixels: %d)" % dark)
        print("ok: gui-pe.exe text drawn")

        # キー 'a': カウンタが増えて背景が青に変わる。
        b.hmp("sendkey a")
        wait_gui_pixel(240, 180, (0x24, 0x71, 0xA3), 15,
                       "GUI PE fill turns blue after key")
        print("ok: gui-pe.exe reacted to WM_KEYDOWN (blue)")

        # クリック: "COUNT n" の表示が変わる。まず左上へ
        # 寄せて位置を確定させ、窓の中へ移動して押す。
        def text_region():
            w3, h3, raw3 = b.screendump(shot_gui)
            out = bytearray()
            for yy in range(surf_y + 90, surf_y + 122):
                k0 = (yy * w3 + surf_x + 60) * 3
                out += raw3[k0:(yy * w3 + surf_x + 172) * 3]
            return bytes(out)

        before_click = text_region()
        # 大きな相対移動は QEMU の PS/2 配送で欠けるので、
        # 他のテストと同じく ±200 以下のステップで動かす。
        # まず左上に飽和させてから (500, 300) へ。
        for _ in range(8):
            b.hmp("mouse_move -200 -200")
        for _ in range(4):
            b.hmp("mouse_move 125 75")
        time.sleep(0.5)
        b.hmp("mouse_button 1")
        time.sleep(0.5)
        b.hmp("mouse_button 0")
        deadline = time.monotonic() + 15
        while text_region() == before_click:
            if time.monotonic() > deadline:
                raise CompatTestFailure(
                    "GUI PE count text did not change after click")
            time.sleep(0.3)
        print("ok: gui-pe.exe reacted to WM_LBUTTONDOWN")

        # 'Q': SendMessage(WM_CLOSE) → DestroyWindow →
        # WM_DESTROY → PostQuitMessage で正常終了する。
        b.hmp("sendkey q")
        b.wait_for("gui-pe: done", 20, "GUI PE finished cleanly")
        b.wait_for("compat: gui-pe.exe exited with code 0.", 20,
                   "GUI PE exit code 0")
        print("ok: run gui-pe.exe (GUI PE end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 子窓とコントロールの PE ゲスト (gui2-pe.exe、
        # 27H2 段階 4) ---
        # EDIT へ打ち、BUTTON のクリックで STATIC が書き
        # 換わり (WM_COMMAND)、MessageBox を OK で閉じ、
        # チェックボックスが反転する。
        def click_at(sx, sy):
            # 現在位置が不定なので左上に飽和させてから
            # ±200 以下のステップで目標へ寄せる。
            for _ in range(8):
                b.hmp("mouse_move -200 -200")
            x, y = sx, sy
            while x > 0 or y > 0:
                dx = min(200, x)
                dy = min(200, y)
                b.hmp("mouse_move %d %d" % (dx, dy))
                x -= dx
                y -= dy
            time.sleep(0.4)
            b.hmp("mouse_button 1")
            time.sleep(0.5)
            b.hmp("mouse_button 0")
            time.sleep(0.3)

        def static_region():
            w3, h3, raw3 = b.screendump(shot_gui)
            out = bytearray()
            for yy in range(surf_y + 106, surf_y + 142):
                k0 = (yy * w3 + surf_x + 60) * 3
                out += raw3[k0:(yy * w3 + surf_x + 360) * 3]
            return bytes(out)

        b.send("run gui2-pe.exe")
        b.wait_for("gui2: controls up", 20, "GUI2 controls created")
        # 親 (40,30) 480x340、子は親クライアント相対:
        # EDIT (60,50) 200x36、BUTTON (280,50) 80x36、
        # STATIC (60,106) 300x36、チェック (380,50) 100x36。
        wait_gui_pixel(500, 350, (0x2E, 0x40, 0x53), 15,
                       "GUI2 parent background")
        print("ok: gui2-pe.exe parent painted")
        wait_gui_pixel(284, 54, (0xF0, 0xF0, 0xF0), 10,
                       "GUI2 button face")
        print("ok: gui2-pe.exe BUTTON child painted")
        wait_gui_pixel(64, 54, (0xFF, 0xFF, 0xFF), 10,
                       "GUI2 edit face")
        print("ok: gui2-pe.exe EDIT child painted")
        wait_gui_pixel(200, 110, (0xF0, 0xF0, 0xF0), 10,
                       "GUI2 static face")
        print("ok: gui2-pe.exe STATIC child painted")
        static_before = static_region()
        # EDIT をクリックして "hi" と打つ。
        click_at(surf_x + 160, surf_y + 68)
        b.hmp("sendkey h")
        time.sleep(0.3)
        b.hmp("sendkey i")
        time.sleep(0.3)
        # BUTTON をクリック: STATIC が "hi" に替わり、
        # MessageBox が開く。
        click_at(surf_x + 320, surf_y + 68)
        b.wait_for("gui2: static=hi", 20,
                   "GUI2 static updated from the edit text")
        print("ok: gui2-pe.exe button click updated the static")
        wait_gui_pixel(152, 168, (0x24, 0x56, 0xA6), 15,
                       "GUI2 message box caption")
        print("ok: gui2-pe.exe MessageBox opened")
        wait_gui_pixel(282, 283, (0xE1, 0xE1, 0xE1), 10,
                       "GUI2 message box OK button")
        # OK をクリックして閉じる (箱はサーフェス中央
        # (150,165) 340x150、OK は中心 (320,290))。
        click_at(surf_x + 320, surf_y + 290)
        b.wait_for("gui2: msgbox ok", 20,
                   "GUI2 MessageBox dismissed with IDOK")
        print("ok: gui2-pe.exe MessageBox returned IDOK")
        deadline = time.monotonic() + 15
        while static_region() == static_before:
            if time.monotonic() > deadline:
                raise CompatTestFailure(
                    "GUI2 static region did not change")
            time.sleep(0.3)
        print("ok: gui2-pe.exe static text visibly changed")
        # チェックボックスをクリックすると反転する。
        click_at(surf_x + 430, surf_y + 68)
        b.wait_for("gui2: check=1", 20, "GUI2 checkbox toggled")
        print("ok: gui2-pe.exe checkbox toggled (BM_GETCHECK)")
        # 親の空き地をクリックしてフォーカスを親へ戻し、
        # 'Q' で正常終了する。
        click_at(surf_x + 100, surf_y + 250)
        b.hmp("sendkey q")
        b.wait_for("gui2: done", 20, "GUI2 finished cleanly")
        b.wait_for("compat: gui2-pe.exe exited with code 0.", 20,
                   "GUI2 exit code 0")
        print("ok: run gui2-pe.exe (child windows + controls)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 2 (evilgui2-pe.exe) ---
        # WM_COMMAND の処理中にアドレス 0 へ書く。コント
        # ロールの通知経路の中で落ちてもゲストだけが終わる。
        b.send("run evilgui2-pe.exe")
        b.wait_for("evil2: up", 20, "evil GUI2 started")
        # ボタンは親相対 (20,20) 100x36 → 絶対中心 (110,68)。
        click_at(surf_x + 110, surf_y + 68)
        b.wait_for("run: evilgui2-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI2 guest killed in WM_COMMAND")
        print("ok: run evilgui2-pe.exe killed inside WM_COMMAND")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI2 crash")
        print("ok: compat layer alive after the GUI2 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- メニュー・LISTBOX・共通ダイアログの PE
        # ゲスト (gui3-pe.exe、27H2 段階 5) ---
        # メニューバーのクリックでポップアップが開き、
        # コマンドが WM_COMMAND で届く。LISTBOX の選択は
        # LBN_SELCHANGE で往復し、GetOpenFileNameA は
        # 選んだパスを返す。
        b.send("run gui3-pe.exe")
        b.wait_for("gui3: lbcount=3", 20,
                   "GUI3 listbox counted its items")
        b.wait_for("gui3: up", 20, "GUI3 window created")
        print("ok: gui3-pe.exe LB_GETCOUNT round-trip")
        # 親は (40,30) 480x340。メニューバーは上端 24px。
        wait_gui_pixel(44, 40, (0xF0, 0xF0, 0xF0), 15,
                       "GUI3 menu bar")
        print("ok: gui3-pe.exe menu bar painted")
        # LISTBOX は (60,70) 200x120、0 番が選択済み。
        wait_gui_pixel(200, 85, (0x24, 0x56, 0xA6), 10,
                       "GUI3 listbox selection")
        print("ok: gui3-pe.exe LISTBOX painted with selection")
        # 3 行目 ("three") をクリック: LBN_SELCHANGE が
        # 親へ届き、ゲストが選択を報告する。
        click_at(surf_x + 100, surf_y + 121)
        b.wait_for("gui3: sel=2:three", 20,
                   "GUI3 listbox selection reported")
        print("ok: gui3-pe.exe LISTBOX LBN_SELCHANGE round-trip")
        # Help メニューを開いて About を選ぶ。
        click_at(surf_x + 160, surf_y + 42)
        wait_gui_pixel(125, 60, (0xF0, 0xF0, 0xF0), 10,
                       "GUI3 help popup")
        print("ok: gui3-pe.exe menu popup opened")
        click_at(surf_x + 150, surf_y + 67)
        b.wait_for("gui3: cmd=203", 20,
                   "GUI3 menu command delivered")
        print("ok: gui3-pe.exe menu WM_COMMAND delivered")
        # File → Open...: 共通ダイアログが開き、初期名の
        # about.txt を OK で確定するとパスが返る。
        click_at(surf_x + 80, surf_y + 42)
        click_at(surf_x + 80, surf_y + 67)
        wait_gui_pixel(104, 90, (0x24, 0x56, 0xA6), 15,
                       "GUI3 file dialog title")
        print("ok: gui3-pe.exe file dialog opened")
        click_at(surf_x + 388, surf_y + 386)
        b.wait_for("gui3: picked=about.txt", 20,
                   "GUI3 file dialog returned the path")
        print("ok: gui3-pe.exe GetOpenFileNameA returned "
              "about.txt")
        # File → Exit で正常終了する。
        click_at(surf_x + 80, surf_y + 42)
        click_at(surf_x + 80, surf_y + 111)
        b.wait_for("gui3: done", 20, "GUI3 finished cleanly")
        b.wait_for("compat: gui3-pe.exe exited with code 0.", 20,
                   "GUI3 exit code 0")
        print("ok: run gui3-pe.exe (menus + listbox + dialog)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 3 (evilgui3-pe.exe) ---
        # メニューコマンドの処理中にアドレス 0 へ書く。
        # メニュー通知の経路の中で落ちてもゲストだけが
        # 終わること。
        b.send("run evilgui3-pe.exe")
        b.wait_for("evil3: up", 20, "evil GUI3 started")
        click_at(surf_x + 80, surf_y + 42)
        click_at(surf_x + 80, surf_y + 67)
        b.wait_for("run: evilgui3-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI3 guest killed in menu command")
        print("ok: run evilgui3-pe.exe killed inside a menu "
              "command handler")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI3 crash")
        print("ok: compat layer alive after the GUI3 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 重なり窓・WM_KEYUP・カーソル・フォント・
        # ダブルクリック・深いサブメニューの PE ゲスト
        # (gui4-pe.exe、27H2 段階 6) ---
        def move_to(sx, sy):
            # click_at と同じ飽和+ステップ移動 (押さない)。
            for _ in range(8):
                b.hmp("mouse_move -200 -200")
            x, y = sx, sy
            while x > 0 or y > 0:
                dx = min(200, x)
                dy = min(200, y)
                b.hmp("mouse_move %d %d" % (dx, dy))
                x -= dx
                y -= dy
            time.sleep(0.4)

        def white_count(x0, y0, x1, y1):
            w3, h3, raw3 = b.screendump(shot_gui)
            n = 0
            for yy in range(y0, y1):
                for xx in range(x0, x1):
                    k = (yy * w3 + xx) * 3
                    if (raw3[k] > 200 and raw3[k + 1] > 200
                            and raw3[k + 2] > 200):
                        n += 1
            return n

        b.send("run gui4-pe.exe")
        b.wait_for("gui4: text-big", 20,
                   "GUI4 painted text with fonts")
        b.wait_for("gui4: up", 20, "GUI4 windows created")
        print("ok: gui4-pe.exe painted with selected fonts")
        # A (40,30) 360x280 紫、B (200,150) 360x280 青緑。
        # 重なり (250,200) は後から作った B の色、A だけの
        # 領域 (350,60) は A の色。
        wait_gui_pixel(250, 200, (0x16, 0xA0, 0x85), 15,
                       "GUI4 overlap shows the front window B")
        print("ok: gui4-pe.exe overlap won by the front window")
        wait_gui_pixel(350, 60, (0x8E, 0x44, 0xAD), 10,
                       "GUI4 window A visible region")
        print("ok: gui4-pe.exe back window painted outside "
              "the overlap")
        # フォント: 28px 太字の帯 (クライアント (240,30))
        # は 12px 通常の帯 (240,90) より白ピクセルが多い。
        big = white_count(surf_x + 280, surf_y + 60,
                          surf_x + 360, surf_y + 88)
        small = white_count(surf_x + 280, surf_y + 120,
                            surf_x + 360, surf_y + 132)
        if not (big > 40 and big > small * 3 // 2):
            raise CompatTestFailure(
                "GUI4 font sizes: big band %d white px, "
                "small band %d" % (big, small))
        print("ok: gui4-pe.exe 28px bold text is larger "
              "than 12px text (white px %d vs %d)"
              % (big, small))
        # キー: 'A' の押下と解放が両方届く。
        b.hmp("sendkey a")
        b.wait_for("gui4: keydown", 20, "GUI4 WM_KEYDOWN")
        b.wait_for("gui4: keyup", 20, "GUI4 WM_KEYUP")
        print("ok: gui4-pe.exe WM_KEYDOWN and WM_KEYUP "
              "delivered")
        # カーソル: マウスを B の上 (300,250) へ寄せて
        # 'C' で I ビームに切り替える。不正 ID は拒否。
        move_to(surf_x + 300, surf_y + 250)
        b.hmp("sendkey c")
        b.wait_for("gui4: cursor=ibeam ok", 20,
                   "GUI4 cursor switched")
        b.wait_for("gui4: cursor-bad rejected", 20,
                   "GUI4 bogus cursor id rejected")
        print("ok: gui4-pe.exe LoadCursorA/SetCursor "
              "round-trip")
        # I ビームの縦棒: マウス列に白が縦に並ぶ。
        stem = white_count(surf_x + 300, surf_y + 242,
                           surf_x + 301, surf_y + 259)
        if stem < 8:
            raise CompatTestFailure(
                "GUI4 I-beam stem: only %d white px in the "
                "mouse column" % stem)
        print("ok: gui4-pe.exe I-beam cursor visible "
              "(stem %d white px)" % stem)
        # LISTBOX 3 行目をダブルクリック: hmp の固定
        # スリープ (0.4s) を経由するとダブルクリックの
        # 間隔 (ホスト設定 1000ms) を超えるので、モニタ
        # へ直接送って間隔を詰める。
        def quick_button(state):
            b.mon.sendall(("mouse_button %d\n" % state)
                          .encode())
            time.sleep(0.05)
            try:
                b.mon.recv(4096)
            except Exception:
                pass

        move_to(surf_x + 160, surf_y + 121)
        quick_button(1)
        time.sleep(0.15)
        quick_button(0)
        time.sleep(0.15)
        quick_button(1)
        time.sleep(0.15)
        quick_button(0)
        b.wait_for("gui4: dblclk", 20, "GUI4 LBN_DBLCLK")
        print("ok: gui4-pe.exe LBN_DBLCLK delivered")
        # 深いサブメニュー: Deep → Sub → Leaf (501)。
        click_at(surf_x + 80, surf_y + 42)
        wait_gui_pixel(50, 60, (0xF0, 0xF0, 0xF0), 10,
                       "GUI4 first popup")
        print("ok: gui4-pe.exe menu popup opened")
        click_at(surf_x + 100, surf_y + 67)
        wait_gui_pixel(170, 62, (0xF0, 0xF0, 0xF0), 10,
                       "GUI4 submenu")
        print("ok: gui4-pe.exe submenu opened")
        click_at(surf_x + 216, surf_y + 69)
        b.wait_for("gui4: cmd=501", 20,
                   "GUI4 submenu leaf command")
        print("ok: gui4-pe.exe two-level submenu command "
              "delivered")
        # 'X' で B を壊すと、露出した A が塗り直されて
        # 重なり部分が A の色に戻る。キー宛先を A へ戻す
        # ため、まず A の本体 (コントロールの無い場所)
        # をクリックする (ダブルクリックでフォーカスが
        # LISTBOX へ移っている)。
        click_at(surf_x + 350, surf_y + 100)
        b.hmp("sendkey x")
        b.wait_for("gui4: b-down", 20, "GUI4 B destroyed")
        wait_gui_pixel(250, 200, (0x8E, 0x44, 0xAD), 15,
                       "GUI4 exposed A repainted")
        print("ok: gui4-pe.exe exposed window repainted "
              "after the front window closed")
        # 'Q' で正常終了する。
        b.hmp("sendkey q")
        b.wait_for("gui4: done", 20, "GUI4 finished cleanly")
        b.wait_for("compat: gui4-pe.exe exited with code 0.",
                   20, "GUI4 exit code 0")
        print("ok: run gui4-pe.exe (stage 6 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 4 (evilgui4-pe.exe) ---
        # WM_KEYUP の処理中にアドレス 0 へ書く。キー解放
        # の経路の中で落ちてもゲストだけが終わること。
        b.send("run evilgui4-pe.exe")
        b.wait_for("evil4: ready", 20, "evil GUI4 started")
        b.hmp("sendkey a")
        b.wait_for("evil4: up", 20, "evil GUI4 saw WM_KEYUP")
        b.wait_for("run: evilgui4-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI4 guest killed in WM_KEYUP")
        print("ok: run evilgui4-pe.exe killed inside "
              "WM_KEYUP")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI4 crash")
        print("ok: compat layer alive after the GUI4 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- タイマー・クリップボード・窓配置・複数行
        # EDIT の PE ゲスト (gui5-pe.exe、27H2 段階 7) ---
        b.send("run gui5-pe.exe")
        b.wait_for("gui5: up", 20, "GUI5 windows created")
        # A (40,30) 360x280 紫、B (200,150) 360x280 青緑:
        # 重なり (250,200) は B、A だけの領域 (100,45)
        # は A の色。ゲストは 'N' を押すまで待つ。
        wait_gui_pixel(250, 200, (0x16, 0xA0, 0x85), 15,
                       "GUI5 overlap shows the front window B")
        wait_gui_pixel(100, 45, (0x8E, 0x44, 0xAD), 10,
                       "GUI5 window A visible region")
        print("ok: gui5-pe.exe initial overlap")
        b.hmp("sendkey n")
        # クリップボードへ書いて読み戻し、一致を報告。
        b.wait_for("gui5: clip=gui5-clip", 20,
                   "GUI5 clipboard round trip")
        print("ok: gui5-pe.exe clipboard text round trip")
        # MoveWindow で B が (420,30) 200x150 へ逃げる:
        # 新しい場所 (450,60) が B の色、重なり (250,200)
        # は露出した A の色に戻る。ゲストは 'N' を押す
        # までその段階で待つ。
        b.wait_for("gui5: moved", 20, "GUI5 B moved away")
        wait_gui_pixel(450, 60, (0x16, 0xA0, 0x85), 15,
                       "GUI5 B at the moved position")
        wait_gui_pixel(250, 200, (0x8E, 0x44, 0xAD), 15,
                       "GUI5 exposed A repainted after move")
        print("ok: gui5-pe.exe MoveWindow moved B and "
              "exposed A repainted")
        b.hmp("sendkey n")
        # B が元の位置へ戻ると重なりは再び B の色。
        b.wait_for("gui5: back", 20, "GUI5 B moved back")
        wait_gui_pixel(250, 200, (0x16, 0xA0, 0x85), 15,
                       "GUI5 overlap is B again")
        print("ok: gui5-pe.exe MoveWindow restored B")
        b.hmp("sendkey n")
        # SetWindowPos(HWND_BOTTOM) で B を奥へ送ると
        # 重なりは A の色になる。
        b.wait_for("gui5: lowered", 20, "GUI5 B lowered")
        wait_gui_pixel(250, 200, (0x8E, 0x44, 0xAD), 15,
                       "GUI5 overlap is A after HWND_BOTTOM")
        print("ok: gui5-pe.exe SetWindowPos HWND_BOTTOM "
              "lowered B")
        b.hmp("sendkey n")
        # タイマーが張られたら、先に複数行 EDIT へ打ち
        # 込む (読み戻しタイマーは 20 秒後)。EDIT は A
        # のクライアント (20,40) 220x68 → 絶対 (60,70)。
        b.wait_for("gui5: timers-set", 20, "GUI5 timers set")
        click_at(surf_x + 80, surf_y + 90)
        for key in ("a", "b", "ret", "c", "d"):
            b.hmp("sendkey %s" % key)
            time.sleep(0.3)
        # WM_TIMER と TIMERPROC の両方が届く。
        b.wait_for("gui5: timer", 30, "GUI5 WM_TIMER delivered")
        print("ok: gui5-pe.exe WM_TIMER delivered")
        b.wait_for("gui5: proc-timer", 30,
                   "GUI5 TIMERPROC called")
        print("ok: gui5-pe.exe TIMERPROC called")
        # 20 秒タイマーが EDIT を読み戻す: 改行は R/N
        # に置換されて "abRNcd" と報告される。
        b.wait_for("gui5: edit=abRNcd", 40,
                   "GUI5 multiline edit readback")
        print("ok: gui5-pe.exe multiline EDIT holds "
              "two lines")
        # A の本体をクリックしてフォーカスを戻し、'Q'
        # で正常終了する。
        click_at(surf_x + 380, surf_y + 60)
        b.hmp("sendkey q")
        b.wait_for("gui5: done", 20, "GUI5 finished cleanly")
        b.wait_for("compat: gui5-pe.exe exited with code 0.",
                   20, "GUI5 exit code 0")
        print("ok: run gui5-pe.exe (stage 7 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 5 (evilgui5-pe.exe) ---
        # TIMERPROC の中でアドレス 0 へ書く。タイマーの
        # コールバック経路の中で落ちてもゲストだけが
        # 終わること。
        b.send("run evilgui5-pe.exe")
        b.wait_for("evil5: ready", 20, "evil GUI5 started")
        b.wait_for("evil5: proc", 30,
                   "evil GUI5 TIMERPROC entered")
        b.wait_for("run: evilgui5-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI5 guest killed in TIMERPROC")
        print("ok: run evilgui5-pe.exe killed inside "
              "TIMERPROC")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI5 crash")
        print("ok: compat layer alive after the GUI5 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- スクロールバー・ダイアログ補助・有効化の
        # PE ゲスト (gui6-pe.exe、27H2 段階 8) ---
        def drag_at(x0, y0, x1, y1):
            # click_at と同じく左上に飽和させてから始点へ
            # 寄せ、押したまま終点へ動かして離す。
            for _ in range(8):
                b.hmp("mouse_move -200 -200")
            x, y = x0, y0
            while x > 0 or y > 0:
                dx = min(200, x)
                dy = min(200, y)
                b.hmp("mouse_move %d %d" % (dx, dy))
                x -= dx
                y -= dy
            time.sleep(0.4)
            b.hmp("mouse_button 1")
            time.sleep(0.5)
            b.hmp("mouse_move %d %d" % (x1 - x0, y1 - y0))
            time.sleep(0.5)
            b.hmp("mouse_button 0")
            time.sleep(0.3)

        b.send("run gui6-pe.exe")
        b.wait_for("gui6: up", 20, "GUI6 window created")
        b.wait_for("gui6: range=0-40", 20,
                   "GUI6 scroll range set")
        b.wait_for("gui6: pos=30", 20, "GUI6 scroll pos set")
        b.wait_for("gui6: int=12345", 20,
                   "GUI6 dialog int round trip")
        b.wait_for("gui6: text=-77", 20,
                   "GUI6 dialog text round trip")
        b.wait_for("gui6: tick ok", 20, "GUI6 tick count")
        b.wait_for("gui6: rel ok", 20, "GUI6 window relations")
        print("ok: gui6-pe.exe scroll APIs and dialog helpers")
        # 水平バー (50,40) 260x20、範囲 0..40・位置 30:
        # つまみは相対 164 から長さ 27 → 中心 (227,50)。
        # 軌道 (150,50)、矢印の面 (52,42)、縦バーの
        # つまみ (490,110) も見る。
        wait_gui_pixel(227, 50, (0xC8, 0xC8, 0xC8), 15,
                       "GUI6 thumb at pos 30")
        wait_gui_pixel(150, 50, (0xE8, 0xE8, 0xE8), 10,
                       "GUI6 scroll track")
        wait_gui_pixel(52, 42, (0xF0, 0xF0, 0xF0), 10,
                       "GUI6 arrow face")
        wait_gui_pixel(490, 110, (0xC8, 0xC8, 0xC8), 10,
                       "GUI6 vertical thumb")
        print("ok: gui6-pe.exe scrollbar rendering")
        # 右矢印 → SB_LINERIGHT、左矢印 → SB_LINELEFT、
        # 縦バーの下矢印 → WM_VSCROLL。ゲストは本物の
        # アプリと同じく SetScrollPos で応答する。
        click_at(surf_x + 300, surf_y + 50)
        b.wait_for("gui6: hscroll=1", 20,
                   "GUI6 line right notified")
        print("ok: gui6-pe.exe arrow click notified")
        click_at(surf_x + 60, surf_y + 50)
        b.wait_for("gui6: hscroll=0", 20,
                   "GUI6 line left notified")
        click_at(surf_x + 490, surf_y + 270)
        b.wait_for("gui6: vscroll=1", 20,
                   "GUI6 vertical scroll notified")
        print("ok: gui6-pe.exe vertical scroll notified")
        # つまみを +40px ドラッグ: THUMBTRACK を経て
        # THUMBPOSITION の位置が 30 より進む。
        drag_at(surf_x + 227, surf_y + 50, surf_x + 267,
                surf_y + 50)
        b.wait_for("gui6: thumbpos ok", 20,
                   "GUI6 thumb drag notified")
        print("ok: gui6-pe.exe thumb drag")
        # 本体をクリックしてフォーカスを窓へ戻し、'N'
        # で無効化の段階へ進む。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey n")
        b.wait_for("gui6: disabled", 20, "GUI6 button disabled")
        wait_gui_pixel(53, 123, (0xE0, 0xE0, 0xE0), 15,
                       "GUI6 disabled button dimmed")
        print("ok: gui6-pe.exe EnableWindow dims the button")
        # 無効なボタンはクリックできない (押せていたら
        # ゲストが bad-click を出して落ちる)。
        click_at(surf_x + 100, surf_y + 134)
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey n")
        b.wait_for("gui6: enabled", 20, "GUI6 button re-enabled")
        print("ok: gui6-pe.exe disabled button ignored clicks")
        click_at(surf_x + 100, surf_y + 134)
        b.wait_for("gui6: clicked", 20,
                   "GUI6 button click after enable")
        print("ok: gui6-pe.exe re-enabled button clicks")
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui6: done", 20, "GUI6 finished cleanly")
        b.wait_for("compat: gui6-pe.exe exited with code 0.",
                   20, "GUI6 exit code 0")
        print("ok: run gui6-pe.exe (stage 8 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # PE ゲスト (gui7-pe.exe、27H2 段階 9) ---
        # テンプレート (30,20) 170x110 単位、8pt →
        # 1 単位 2px: ダイアログは画面 (60,40) 340x220。
        # EDIT は絶対 (80,60) 200x24、LISTBOX は
        # (300,60) 90x60、OK は (300,220) 80x24。
        b.send("run gui7-pe.exe")
        b.wait_for("gui7: up", 20, "GUI7 window created")
        b.wait_for("gui7: init", 20,
                   "GUI7 dialog WM_INITDIALOG ran")
        print("ok: gui7-pe.exe modal dialog created")
        wait_gui_pixel(65, 45, (0xF0, 0xF0, 0xF0), 15,
                       "GUI7 dialog face color")
        print("ok: gui7-pe.exe dialog background painted")
        click_at(surf_x + 345, surf_y + 70)
        b.wait_for("gui7: lbsel", 20,
                   "GUI7 listbox selection notified")
        print("ok: gui7-pe.exe LBN_SELCHANGE delivered")
        click_at(surf_x + 180, surf_y + 72)
        b.hmp("sendkey z")
        click_at(surf_x + 340, surf_y + 232)
        b.wait_for("gui7: edit=abcz", 20,
                   "GUI7 dialog edit read back at IDOK")
        b.wait_for("gui7: ret ok", 20,
                   "GUI7 DialogBox returned 42")
        print("ok: gui7-pe.exe modal dialog round trip")
        b.wait_for("gui7: em ok", 20,
                   "GUI7 EDIT messages verified")
        print("ok: gui7-pe.exe EM_* messages")
        b.wait_for("gui7: minit", 20,
                   "GUI7 modeless WM_INITDIALOG ran")
        b.wait_for("gui7: modeless up", 20,
                   "GUI7 modeless dialog created")
        b.wait_for("gui7: enddlg0", 20,
                   "GUI7 EndDialog refused the modeless dialog")
        wait_gui_pixel(65, 45, (0xF0, 0xF0, 0xF0), 15,
                       "GUI7 modeless dialog face color")
        click_at(surf_x + 340, surf_y + 232)
        b.wait_for("gui7: modeless ok", 20,
                   "GUI7 modeless OK handled")
        print("ok: gui7-pe.exe modeless dialog")
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui7: done", 20, "GUI7 finished cleanly")
        b.wait_for("compat: gui7-pe.exe exited with code 0.",
                   20, "GUI7 exit code 0")
        print("ok: run gui7-pe.exe (stage 9 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 7 (evilgui7-pe.exe) ---
        # モーダルダイアログの DlgProc が WM_COMMAND
        # (IDOK) の処理中にアドレス 0 へ書く。モーダル
        # 配送の経路の中で落ちてもゲストだけが終わる
        # こと。
        b.send("run evilgui7-pe.exe")
        b.wait_for("evil7: ready", 20, "evil GUI7 started")
        b.wait_for("evil7: init", 20,
                   "evil GUI7 dialog initialised")
        click_at(surf_x + 340, surf_y + 232)
        b.wait_for("evil7: cmd", 20,
                   "evil GUI7 saw WM_COMMAND")
        b.wait_for("run: evilgui7-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI7 guest killed in DlgProc")
        print("ok: run evilgui7-pe.exe killed inside "
              "DlgProc")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI7 crash")
        print("ok: compat layer alive after the GUI7 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- COMBOBOX とダイアログのキー処理の PE
        # ゲスト (gui8-pe.exe、27H2 段階 10) ---
        # 窓 A は (40,30) 480x340、コンボ 401 は絶対
        # (50,40) 200x120 (編集部は上 24px、ボタンは
        # 右端 18px)。ダイアログは gui7 と同じく
        # (60,40) 340x220、コンボ 502 は絶対
        # (80,100) 200x80。
        b.send("run gui8-pe.exe")
        b.wait_for("gui8: up", 20, "GUI8 window created")
        b.wait_for("gui8: combo up", 20, "GUI8 combo filled")
        print("ok: gui8-pe.exe window and combo created")
        wait_gui_pixel(60, 50, (0xFF, 0xFF, 0xFF), 15,
                       "GUI8 combo edit part")
        wait_gui_pixel(234, 44, (0xF0, 0xF0, 0xF0), 10,
                       "GUI8 combo drop button")
        print("ok: gui8-pe.exe combo rendering")
        # ドロップボタンを押すと一覧が開く。
        click_at(surf_x + 241, surf_y + 52)
        b.wait_for("gui8: dropped", 20, "GUI8 CBN_DROPDOWN")
        wait_gui_pixel(200, 74, (0x24, 0x56, 0xA6), 15,
                       "GUI8 dropped list hot row")
        wait_gui_pixel(200, 94, (0xFF, 0xFF, 0xFF), 10,
                       "GUI8 dropped list body")
        print("ok: gui8-pe.exe dropdown opened")
        # 3 行目 (gamma) をクリックして確定する。
        click_at(surf_x + 150, surf_y + 114)
        b.wait_for("gui8: sel=2:gamma", 20,
                   "GUI8 click selected gamma")
        print("ok: gui8-pe.exe CBN_SELCHANGE from the list")
        # 編集部の文字側をクリックして打鍵すると
        # CBN_EDITCHANGE が来る。
        click_at(surf_x + 100, surf_y + 52)
        b.hmp("sendkey x")
        b.wait_for("gui8: editchg", 20, "GUI8 CBN_EDITCHANGE")
        print("ok: gui8-pe.exe edit change notified")
        # Tab 移動: EDIT 402 → (Tab) → 403 →
        # (Shift+Tab) → 402。打鍵の届き先で確かめる。
        click_at(surf_x + 100, surf_y + 192)
        b.hmp("sendkey a")
        b.wait_for("gui8: e402", 20, "GUI8 typing in EDIT 402")
        b.hmp("sendkey tab")
        b.hmp("sendkey b")
        b.wait_for("gui8: e403", 20,
                   "GUI8 Tab moved to EDIT 403")
        b.hmp("sendkey shift-tab")
        b.hmp("sendkey c")
        b.wait_for("gui8: e402", 20,
                   "GUI8 Shift+Tab moved back to EDIT 402")
        print("ok: gui8-pe.exe Tab navigation")
        # Tab を 2 回でボタン 404 へ、Enter でクリック。
        b.hmp("sendkey tab")
        b.hmp("sendkey tab")
        b.hmp("sendkey ret")
        b.wait_for("gui8: btn", 20,
                   "GUI8 Enter clicked the button")
        print("ok: gui8-pe.exe button via Tab and Enter")
        # 本体をクリックして 'D' でダイアログを開く。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey d")
        b.wait_for("gui8: dlg init", 20, "GUI8 dialog opened")
        wait_gui_pixel(65, 45, (0xF0, 0xF0, 0xF0), 15,
                       "GUI8 dialog face color")
        print("ok: gui8-pe.exe dialog created")
        # Tab でコンボへ移り、下キーで選択する。
        b.hmp("sendkey tab")
        b.hmp("sendkey down")
        b.wait_for("gui8: dlgcb=0:one", 20,
                   "GUI8 dialog combo selection")
        print("ok: gui8-pe.exe dialog Tab and selection")
        # ドロップを開いて 2 行目 (two) を選ぶ。
        click_at(surf_x + 271, surf_y + 112)
        wait_gui_pixel(250, 130, (0x24, 0x56, 0xA6), 15,
                       "GUI8 dialog dropped hot row")
        wait_gui_pixel(90, 172, (0xFF, 0xFF, 0xFF), 10,
                       "GUI8 dialog dropped list body")
        click_at(surf_x + 150, surf_y + 154)
        b.wait_for("gui8: dlgcb=1:two", 20,
                   "GUI8 dialog list click selected two")
        print("ok: gui8-pe.exe dialog dropdown selection")
        # Enter で既定ボタン (IDOK) が効く。
        b.hmp("sendkey ret")
        b.wait_for("gui8: dlg ok", 20,
                   "GUI8 dialog default button")
        b.wait_for("gui8: dlg ret ok", 20,
                   "GUI8 DialogBox returned 9")
        print("ok: gui8-pe.exe dialog Enter default")
        # もう一度開いて Esc で IDCANCEL。
        b.wait_for("gui8: dlg init", 20, "GUI8 dialog reopened")
        b.hmp("sendkey esc")
        b.wait_for("gui8: dlg esc", 20, "GUI8 dialog Esc")
        b.wait_for("gui8: dlg esc ok", 20,
                   "GUI8 DialogBox returned 2")
        b.wait_for("gui8: done", 20, "GUI8 finished cleanly")
        b.wait_for("compat: gui8-pe.exe exited with code 0.",
                   20, "GUI8 exit code 0")
        print("ok: run gui8-pe.exe (stage 10 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 8 (evilgui8-pe.exe) ---
        # CBN_SELCHANGE の処理中にアドレス 0 へ書く。
        b.send("run evilgui8-pe.exe")
        b.wait_for("evil8: ready", 20, "evil GUI8 started")
        b.wait_for("evil8: init", 20,
                   "evil GUI8 dialog initialised")
        click_at(surf_x + 271, surf_y + 72)
        click_at(surf_x + 150, surf_y + 114)
        b.wait_for("evil8: selchg", 20,
                   "evil GUI8 saw CBN_SELCHANGE")
        b.wait_for("run: evilgui8-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI8 guest killed in CBN_SELCHANGE")
        print("ok: run evilgui8-pe.exe killed inside "
              "CBN_SELCHANGE")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI8 crash")
        print("ok: compat layer alive after the GUI8 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- ファイルダイアログの複数選択と EDIT の
        # 仕上げの PE ゲスト (gui9-pe.exe、27H2 段階 11) ---
        # ゲストが g9/ に 3 ファイル作ってから複数選択の
        # Open ダイアログ (初期フォルダ g9) を開く。
        # ダイアログは (100,75) 440x330、一覧は (112,139)
        # から行高 20 で、行 0 = ".."、行 1 = a.txt、
        # 行 2 = b.txt、行 3 = c.txt。
        # ゲスト終了直後はシリアル送信がまれに落ちる
        # (エコーが返らない) ので、エコーを確認して
        # 届いていなければ再送する。
        for _try in range(3):
            b.send("run gui9-pe.exe")
            try:
                b.wait_for("run gui9-pe.exe", 5,
                           "GUI9 run echo")
                break
            except CompatTestFailure:
                if _try == 2:
                    raise
        wait_gui_pixel(200, 90, (0x24, 0x56, 0xA6), 20,
                       "GUI9 open dialog title bar")
        print("ok: gui9-pe.exe multi-select dialog opened")
        click_at(surf_x + 200, surf_y + 169)   # a.txt に印
        click_at(surf_x + 200, surf_y + 189)   # b.txt に印
        wait_gui_pixel(200, 169, (0x3A, 0x6E, 0xA5), 15,
                       "GUI9 marked row colour")
        print("ok: gui9-pe.exe two files marked")
        click_at(surf_x + 380, surf_y + 385)   # Open
        b.wait_for("gui9: multi=g9|a.txt|b.txt", 20,
                   "GUI9 multi-select result")
        print("ok: gui9-pe.exe multi-select returned "
              "dir and two names")
        # 保存ダイアログと上書き確認: Save → 確認で
        # No (ダイアログへ戻る) → Save → Yes (確定)。
        wait_gui_pixel(200, 90, (0x24, 0x56, 0xA6), 20,
                       "GUI9 save dialog title bar")
        click_at(surf_x + 380, surf_y + 385)   # Save
        wait_gui_pixel(230, 285, (0xE1, 0xE1, 0xE1), 15,
                       "GUI9 overwrite prompt Yes button")
        print("ok: gui9-pe.exe overwrite prompt shown")
        click_at(surf_x + 370, surf_y + 290)   # No
        wait_gui_pixel(230, 285, (0xFF, 0xFF, 0xFF), 15,
                       "GUI9 prompt closed back to dialog")
        print("ok: gui9-pe.exe No returned to the dialog")
        click_at(surf_x + 380, surf_y + 385)   # Save
        wait_gui_pixel(230, 285, (0xE1, 0xE1, 0xE1), 15,
                       "GUI9 overwrite prompt again")
        click_at(surf_x + 260, surf_y + 290)   # Yes
        b.wait_for("gui9: saved=g9/a.txt", 20,
                   "GUI9 save confirmed after Yes")
        print("ok: gui9-pe.exe overwrite confirmed")
        b.wait_for("gui9: up", 20, "GUI9 window created")
        b.wait_for("gui9: editmsg ok", 20,
                   "GUI9 EDIT message checks")
        print("ok: gui9-pe.exe EDIT messages verified")
        # EDIT 601 は絶対 (50,40) 200x24。打鍵すると
        # EN_CHANGE で本文が報告される。
        click_at(surf_x + 150, surf_y + 52)
        b.hmp("sendkey a")
        b.hmp("sendkey x")
        b.hmp("sendkey c")
        b.wait_for("gui9: edit=axc", 20, "GUI9 typing")
        print("ok: gui9-pe.exe typing reported")
        # Shift+左で末尾 1 文字を選択し、打鍵で置換。
        b.hmp("sendkey shift-left")
        b.hmp("sendkey z")
        b.wait_for("gui9: edit=axz", 20,
                   "GUI9 shift selection replaced")
        print("ok: gui9-pe.exe shift selection replaced "
              "by typing")
        # パスワード文字: ボタン 602 (絶対 (50,80)
        # 80x26) を押すと表示が伏せ字 (同じ字形が
        # 並ぶ) になり、本文の報告は実文字列のまま。
        def edit_cells():
            w3, h3, raw3 = b.screendump(shot_gui)
            cells = []
            for cx0 in (54, 66, 78):
                out = bytearray()
                for yy in range(surf_y + 42, surf_y + 56):
                    k0 = (yy * w3 + surf_x + cx0) * 3
                    out += raw3[k0:(yy * w3 + surf_x +
                                    cx0 + 12) * 3]
                cells.append(bytes(out))
            return cells

        cells_before = edit_cells()
        if cells_before[0] == cells_before[1]:
            raise CompatTestFailure(
                "GUI9 edit glyphs unexpectedly identical")
        click_at(surf_x + 90, surf_y + 92)
        b.wait_for("gui9: pwset", 20, "GUI9 password set")
        b.wait_for("gui9: pwtext=axz", 20,
                   "GUI9 real text kept")
        cells_after = edit_cells()
        if cells_after[0] != cells_after[1] or \
                cells_after[1] != cells_after[2]:
            raise CompatTestFailure(
                "GUI9 masked glyphs are not uniform")
        if cells_after[0] == cells_before[0]:
            raise CompatTestFailure(
                "GUI9 masked glyph did not change")
        print("ok: gui9-pe.exe password char masks the "
              "edit text")
        # 本体をクリックして 'Q' で正常終了。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui9: done", 20, "GUI9 finished")
        b.wait_for("compat: gui9-pe.exe exited with code 0.",
                   20, "GUI9 exit code 0")
        print("ok: run gui9-pe.exe (stage 11 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 検索・項目データ・CF_UNICODETEXT・
        # フォーカス矩形・下線の PE ゲスト
        # (gui10-pe.exe、27H2 段階 12) ---
        # ゲスト終了直後は run のエコーがまれに
        # 落ちる (gui9 と同じ) ので再送する。
        for _attempt in range(3):
            b.send("run gui10-pe.exe")
            try:
                b.wait_for("run gui10-pe.exe", 5,
                           "GUI10 run echo")
                break
            except CompatTestFailure:
                continue
        b.wait_for("gui10: up", 20, "GUI10 window created")
        b.wait_for("gui10: find ok", 20,
                   "GUI10 listbox find and item data")
        print("ok: gui10-pe.exe listbox find and item data")
        b.wait_for("gui10: cbfind ok", 20,
                   "GUI10 combo find and item data")
        print("ok: gui10-pe.exe combo find and item data")
        b.wait_for("gui10: clip=Hiあ", 20,
                   "GUI10 clipboard conversion")
        print("ok: gui10-pe.exe CF_UNICODETEXT round trip")
        b.wait_for("gui10: font ok", 20,
                   "GUI10 underline TextOut")
        # 下線: 文字は表面 (50,320) から 32px。下端
        # 内側の y 349 は黒く、取消線の位置 y 336 は
        # 地色のまま (字形の届かない x 110 で見る)。
        wait_gui_pixel(110, 349, (0x00, 0x00, 0x00), 15,
                       "GUI10 underline pixel")
        wait_gui_pixel(110, 336, (0x2E, 0x86, 0xC1), 10,
                       "GUI10 no strikeout pixel")
        print("ok: gui10-pe.exe underline drawn")
        b.wait_for("gui10: ready", 20, "GUI10 ready")
        # ボタン 603 (表面 (50,280)、80x26) の中央を
        # クリックしてフォーカスさせ、点線を見る:
        # 上端の (52,282) と (53,282) が黒、下端は
        # (52,303) が点で (54,303) が地色の空き。
        # 空きと消去の確認は下端で見る: ボタンの題字
        # "Focus" は左上 (52,282) 付近に白インクで
        # 描かれており、上端の空きは題字と重なって
        # 地色にならないため。
        click_at(surf_x + 90, surf_y + 293)
        wait_gui_pixel(52, 282, (0x00, 0x00, 0x00), 15,
                       "GUI10 button focus rect dot")
        wait_gui_pixel(53, 282, (0x00, 0x00, 0x00), 10,
                       "GUI10 button focus rect dot 2")
        wait_gui_pixel(52, 303, (0x00, 0x00, 0x00), 10,
                       "GUI10 button focus rect bottom")
        wait_gui_pixel(54, 303, (0xF0, 0xF0, 0xF0), 10,
                       "GUI10 button focus rect gap")
        print("ok: gui10-pe.exe focus rect on the button")
        # Tab で EDIT 604 (表面 (140,280)) へ移動:
        # ボタンの点は消え、EDIT に点が出る。消去の
        # 確認も題字と重ならない下端の点で見る。
        b.hmp("sendkey tab")
        wait_gui_pixel(142, 282, (0x00, 0x00, 0x00), 15,
                       "GUI10 edit focus rect dot")
        wait_gui_pixel(52, 303, (0xF0, 0xF0, 0xF0), 10,
                       "GUI10 button focus rect cleared")
        print("ok: gui10-pe.exe focus rect moved by Tab")
        # 本体をクリックして 'Q' で正常終了。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui10: done", 20, "GUI10 finished")
        b.wait_for("compat: gui10-pe.exe exited with code 0.",
                   20, "GUI10 exit code 0")
        print("ok: run gui10-pe.exe (stage 12 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 深いサブメニュー・ニーモニック・小さな
        # API の PE ゲスト (gui11-pe.exe、27H2 段階 13) ---
        for _attempt in range(3):
            b.send("run gui11-pe.exe")
            try:
                b.wait_for("run gui11-pe.exe", 5,
                           "GUI11 run echo")
                break
            except CompatTestFailure:
                continue
        b.wait_for("gui11: up", 20, "GUI11 window created")
        b.wait_for("gui11: api ok", 20,
                   "GUI11 small messages verified")
        print("ok: gui11-pe.exe CB/LB item height and "
              "dropped rect")
        b.wait_for("gui11: ready", 20, "GUI11 ready")
        # バーの下線: "&File" の F のセル (表面 x 48〜57、
        # 下線は y 44〜45) の右端 (56,45) は字形が無く、
        # 下線だけが白くする。"A&&B" (3 番目の項目、
        # 文字は x 208 から) にはニーモニックが無い
        # ので、A のセル (213,45) と B のセル (241,45)
        # は地の黒のまま。
        wait_gui_pixel(56, 45, (0xFF, 0xFF, 0xFF), 15,
                       "GUI11 bar mnemonic underline")
        wait_gui_pixel(213, 45, (0x00, 0x00, 0x00), 10,
                       "GUI11 no underline for && (A)")
        wait_gui_pixel(241, 45, (0x00, 0x00, 0x00), 10,
                       "GUI11 no underline for && (B)")
        print("ok: gui11-pe.exe bar mnemonic underline")
        # Alt+F で File ポップアップ (表面 (40,54)
        # 120x70) が開く。"&Open" の O の下線は
        # (60,71)。3 行目 "A&B" の行には下線が無い
        # ((65,115) は黒のまま)。
        b.hmp("sendkey alt-f")
        wait_gui_pixel(100, 100, (0xF0, 0xF0, 0xF0), 15,
                       "GUI11 File popup opened by Alt+F")
        wait_gui_pixel(60, 71, (0xFF, 0xFF, 0xFF), 10,
                       "GUI11 popup mnemonic underline")
        wait_gui_pixel(65, 115, (0x00, 0x00, 0x00), 10,
                       "GUI11 no underline in popup && item")
        print("ok: gui11-pe.exe Alt+F opened the menu")
        # 開いたメニュー内で x を押すと E&xit (412)。
        b.hmp("sendkey x")
        b.wait_for("gui11: cmd=412", 20,
                   "GUI11 mnemonic ran E&xit")
        print("ok: gui11-pe.exe mnemonic executed an item")
        # Alt+H はバーのコマンド項目 &Help (402) を
        # 直接実行する。
        b.hmp("sendkey alt-h")
        b.wait_for("gui11: cmd=402", 20,
                   "GUI11 Alt+H ran the bar command")
        print("ok: gui11-pe.exe Alt+H bar command")
        # Alt+D で Deep を開き、Down+Enter で連鎖を
        # 辿る。各段は 2 項目 (Next + 通常項目) で
        # 高さ 48、位置は右へ 116px / 下へ 2px ずつ
        # ずれ、右端で x=520 に止まる。7 回辿ると
        # 8 階層目 (520,68) が開く。
        b.hmp("sendkey alt-d")
        wait_gui_pixel(130, 60, (0xF0, 0xF0, 0xF0), 15,
                       "GUI11 Deep level 1 opened")
        for _lv in range(7):
            b.hmp("sendkey down")
            time.sleep(0.3)
            b.hmp("sendkey ret")
            time.sleep(0.3)
        wait_gui_pixel(600, 100, (0xF0, 0xF0, 0xF0), 15,
                       "GUI11 submenu level 8 opened")
        print("ok: gui11-pe.exe 8 submenu levels opened")
        # 9 階層目は開かない: 開いていれば (522,117)
        # に 9 段目の下枠 (灰色) が出るはずが、地の
        # 黒のまま。そして Down+Enter は 8 階層目の
        # &Bottom (420) を実行する (9 段目が開いて
        # いればそちらの 421 になる)。
        b.hmp("sendkey down")
        time.sleep(0.3)
        b.hmp("sendkey ret")
        time.sleep(0.5)
        wait_gui_pixel(522, 117, (0x00, 0x00, 0x00), 10,
                       "GUI11 9th level did not open")
        b.hmp("sendkey down")
        time.sleep(0.3)
        b.hmp("sendkey ret")
        b.wait_for("gui11: cmd=420", 20,
                   "GUI11 deepest command ran")
        print("ok: gui11-pe.exe 9th level refused, "
              "level 8 command ran")
        # Esc は 1 階層ずつ閉じる: 4 階層開いて Esc、
        # 最深だった場所 (474,62) は窓の地色に戻り、
        # 残りの階層は顔色のまま ((360,90) は 3 階層目
        # の 2 行目で、強調行ではない場所)。
        b.hmp("sendkey alt-d")
        wait_gui_pixel(130, 60, (0xF0, 0xF0, 0xF0), 15,
                       "GUI11 Deep reopened")
        for _lv in range(3):
            b.hmp("sendkey down")
            time.sleep(0.3)
            b.hmp("sendkey ret")
            time.sleep(0.3)
        wait_gui_pixel(474, 62, (0xF0, 0xF0, 0xF0), 15,
                       "GUI11 level 4 opened")
        b.hmp("sendkey esc")
        wait_gui_pixel(474, 62, (0x2E, 0x86, 0xC1), 15,
                       "GUI11 Esc closed the deepest level")
        wait_gui_pixel(360, 90, (0xF0, 0xF0, 0xF0), 10,
                       "GUI11 level 3 still open after Esc")
        print("ok: gui11-pe.exe Esc closes one level")
        b.hmp("sendkey esc")
        time.sleep(0.3)
        b.hmp("sendkey esc")
        time.sleep(0.3)
        b.hmp("sendkey esc")
        wait_gui_pixel(122, 56, (0x2E, 0x86, 0xC1), 15,
                       "GUI11 all levels closed")
        print("ok: gui11-pe.exe Esc closed every level")
        # 本体をクリックして 'Q' で正常終了。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui11: done", 20, "GUI11 finished")
        b.wait_for("compat: gui11-pe.exe exited with code 0.",
                   20, "GUI11 exit code 0")
        print("ok: run gui11-pe.exe (stage 13 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- DLGTEMPLATEEX・斜体・オーナードローの
        # PE ゲスト (gui12-pe.exe、27H2 段階 14) ---
        # ダイアログは単位 (20,20) 200x120 → 表面
        # (40,40) 400x240。LISTBOX は (10,10) 120x60
        # 単位 → 表面 (60,60) 240x120、行高は
        # WM_MEASUREITEM で決めた 28。ゲストは
        # WM_DRAWITEM で項目 0=赤、1=緑、2=青に塗る。
        for _attempt in range(3):
            b.send("run gui12-pe.exe")
            try:
                b.wait_for("run gui12-pe.exe", 5,
                           "GUI12 run echo")
                break
            except CompatTestFailure:
                continue
        b.wait_for("gui12: up", 20, "GUI12 window created")
        b.wait_for("gui12: measure ok", 20,
                   "GUI12 WM_MEASUREITEM answered")
        b.wait_for("gui12: dlg ok", 20,
                   "GUI12 EX dialog initialised")
        b.wait_for("gui12: draw ok", 20,
                   "GUI12 WM_DRAWITEM delivered")
        print("ok: gui12-pe.exe EX dialog owner-draw "
              "callbacks")
        # 項目の色: 項目 0 の中央 (180,75) は赤、
        # 項目 1 の中央 (180,103) は緑、項目 2 の
        # 中央 (180,131) は青 (表面座標)。
        wait_gui_pixel(180, 75, (0xFF, 0x00, 0x00), 15,
                       "GUI12 item 0 drawn red")
        wait_gui_pixel(180, 103, (0x00, 0xFF, 0x00), 10,
                       "GUI12 item 1 drawn green")
        wait_gui_pixel(180, 131, (0x00, 0x00, 0xFF), 10,
                       "GUI12 item 2 drawn blue")
        print("ok: gui12-pe.exe owner-draw item colours")
        # 項目 2 をクリックすると LBN_SELCHANGE で
        # ダイアログが EndDialog(7) して閉じる。
        click_at(surf_x + 180, surf_y + 131)
        b.wait_for("gui12: sel ok", 20,
                   "GUI12 selchange reported")
        b.wait_for("gui12: dlg done", 20,
                   "GUI12 dialog returned 7")
        print("ok: gui12-pe.exe click ended the EX dialog")
        # 斜体はゲスト自身が GetPixel で検証する。
        b.wait_for("gui12: italic ok", 20,
                   "GUI12 italic shear verified")
        print("ok: gui12-pe.exe synthesized italic")
        b.wait_for("gui12: ready", 20, "GUI12 ready")
        # 本体をクリックして 'Q' で正常終了。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui12: done", 20, "GUI12 finished")
        b.wait_for("compat: gui12-pe.exe exited with code 0.",
                   20, "GUI12 exit code 0")
        print("ok: run gui12-pe.exe (stage 14 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- オーナードローメニューと CF_DIB の
        # PE ゲスト (gui13-pe.exe、27H2 段階 15) ---
        # 窓は表面 (40,30) 480x340。バー項目は
        # 測定で幅 120 になりゲストが緑で塗る。
        # ポップアップは (40,54) に 160x56 で開き、
        # 項目 501 (チェック付き) を赤、502 を緑に
        # 塗る。TrackPopupMenu は (100,100) に開き、
        # 601 を青、602 を赤に塗る。
        for _attempt in range(3):
            b.send("run gui13-pe.exe")
            try:
                b.wait_for("run gui13-pe.exe", 5,
                           "GUI13 run echo")
                break
            except CompatTestFailure:
                continue
        b.wait_for("gui13: up", 20, "GUI13 window created")
        b.wait_for("gui13: dib ok", 20,
                   "GUI13 CF_DIB round trip")
        b.wait_for("gui13: measure ok", 20,
                   "GUI13 menu WM_MEASUREITEM answered")
        b.wait_for("gui13: bar draw ok", 20,
                   "GUI13 bar item WM_DRAWITEM delivered")
        print("ok: gui13-pe.exe clipboard + menu measure "
              "and bar draw")
        wait_gui_pixel(100, 42, (0x00, 0xFF, 0x00), 15,
                       "GUI13 bar item painted green")
        b.wait_for("gui13: ready", 20, "GUI13 ready")
        # バー項目をクリックしてポップアップを開く。
        click_at(surf_x + 100, surf_y + 42)
        b.wait_for("gui13: draw ok", 20,
                   "GUI13 popup items drawn by the guest")
        wait_gui_pixel(120, 69, (0xFF, 0x00, 0x00), 15,
                       "GUI13 item 501 painted red")
        wait_gui_pixel(120, 95, (0x00, 0xFF, 0x00), 10,
                       "GUI13 item 502 painted green")
        print("ok: gui13-pe.exe owner-draw popup colours")
        # 項目 501 をクリックすると WM_COMMAND が
        # 来て、ゲストが TrackPopupMenu を出す。
        click_at(surf_x + 120, surf_y + 69)
        b.wait_for("gui13: cmd ok", 20,
                   "GUI13 menu command delivered")
        b.wait_for("gui13: track draw ok", 20,
                   "GUI13 tracked popup items drawn")
        wait_gui_pixel(180, 115, (0x00, 0x00, 0xFF), 15,
                       "GUI13 item 601 painted blue")
        wait_gui_pixel(180, 141, (0xFF, 0x00, 0x00), 10,
                       "GUI13 item 602 painted red")
        print("ok: gui13-pe.exe TrackPopupMenu owner-draw")
        # 項目 601 をクリックすると戻り値 601。
        click_at(surf_x + 180, surf_y + 115)
        b.wait_for("gui13: track ok", 20,
                   "GUI13 TrackPopupMenu returned 601")
        print("ok: gui13-pe.exe tracked popup command")
        # 本体をクリックして 'Q' で正常終了。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui13: done", 20, "GUI13 finished")
        b.wait_for("compat: gui13-pe.exe exited with code 0.",
                   20, "GUI13 exit code 0")
        print("ok: run gui13-pe.exe (stage 15 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 可変高オーナードロー、ドロップダウン、
        # CF_BITMAP、WS_EX_TOPMOST の PE ゲスト
        # (gui14-pe.exe、27H2 段階 16) ---
        # 窓は表面 (40,30) 480x340。LISTBOX は
        # (50,40) 200x150 で項目高 18/25/32、ゲストが
        # 緑で塗る。コンボは (50,210) 200x26、表示部を
        # 青で塗る。ドロップは (50,234) 200x68 で開き、
        # 項目高 22、選択中は赤・他は緑。
        def move_at(sx, sy):
            for _ in range(8):
                b.hmp("mouse_move -200 -200")
            x, y = sx, sy
            while x > 0 or y > 0:
                dx = min(200, x)
                dy = min(200, y)
                b.hmp("mouse_move %d %d" % (dx, dy))
                x -= dx
                y -= dy
            time.sleep(0.4)

        for _attempt in range(3):
            b.send("run gui14-pe.exe")
            try:
                b.wait_for("run gui14-pe.exe", 5,
                           "GUI14 run echo")
                break
            except CompatTestFailure:
                continue
        b.wait_for("gui14: up", 20, "GUI14 window created")
        b.wait_for("gui14: bmp ok", 20,
                   "GUI14 CF_BITMAP round trip")
        b.wait_for("gui14: topmost ok", 20,
                   "GUI14 WS_EX_TOPMOST band verified")
        b.wait_for("gui14: var draw ok", 20,
                   "GUI14 variable item rects delivered")
        b.wait_for("gui14: var ok", 20,
                   "GUI14 variable heights and caret")
        print("ok: gui14-pe.exe variable listbox + bitmap "
              "+ topmost")
        wait_gui_pixel(100, 50, (0x00, 0xFF, 0x00), 15,
                       "GUI14 listbox item 0 painted green")
        wait_gui_pixel(100, 100, (0x00, 0xFF, 0x00), 10,
                       "GUI14 listbox item 2 painted green")
        b.wait_for("gui14: disp ok", 20,
                   "GUI14 combo display part drawn")
        b.wait_for("gui14: ready", 20, "GUI14 ready")
        wait_gui_pixel(100, 220, (0x00, 0x00, 0xFF), 15,
                       "GUI14 display part painted blue")
        # コンボをクリックしてドロップを開く。
        click_at(surf_x + 60, surf_y + 220)
        b.wait_for("gui14: drop ok", 20,
                   "GUI14 drop items drawn by the guest")
        wait_gui_pixel(60, 245, (0x00, 0xFF, 0x00), 15,
                       "GUI14 drop item 0 painted green")
        wait_gui_pixel(60, 265, (0xFF, 0x00, 0x00), 10,
                       "GUI14 drop item 1 painted red")
        print("ok: gui14-pe.exe owner-draw dropdown list")
        # 項目 2 の上へ移動すると ODA_SELECT が届く。
        move_at(surf_x + 60, surf_y + 290)
        b.wait_for("gui14: hot ok", 20,
                   "GUI14 hot item redrawn with ODA_SELECT")
        print("ok: gui14-pe.exe dropdown hot tracking")
        # Enter で確定し CBN_SELCHANGE が届く。
        b.hmp("sendkey ret")
        b.wait_for("gui14: sel ok", 20,
                   "GUI14 Enter committed the selection")
        print("ok: gui14-pe.exe dropdown commit")
        # 本体をクリックして 'Q' で正常終了。
        click_at(surf_x + 400, surf_y + 300)
        b.hmp("sendkey q")
        b.wait_for("gui14: done", 20, "GUI14 finished")
        b.wait_for("compat: gui14-pe.exe exited with code 0.",
                   20, "GUI14 exit code 0")
        print("ok: run gui14-pe.exe (stage 16 end to end)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 10 (evilgui10-pe.exe) ---
        # メニューの WM_DRAWITEM の処理中にアドレス
        # 0 へ書く。新しいコールバック経路の中で
        # 落ちてもゲストだけが終わること。
        b.send("run evilgui10-pe.exe")
        b.wait_for("evil10: ready", 20, "evil GUI10 started")
        b.wait_for("evil10: draw", 20,
                   "evil GUI10 saw menu WM_DRAWITEM")
        b.wait_for("run: evilgui10-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI10 guest killed in WM_DRAWITEM")
        print("ok: run evilgui10-pe.exe killed inside "
              "menu WM_DRAWITEM")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI10 crash")
        print("ok: compat layer alive after the GUI10 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 9 (evilgui9-pe.exe) ---
        # WM_DRAWITEM の処理中にアドレス 0 へ書く。
        # オーナードローのコールバック経路の中で
        # 落ちてもゲストだけが終わること。
        b.send("run evilgui9-pe.exe")
        b.wait_for("evil9: ready", 20, "evil GUI9 started")
        b.wait_for("evil9: init", 20,
                   "evil GUI9 dialog initialised")
        b.wait_for("evil9: draw", 20,
                   "evil GUI9 saw WM_DRAWITEM")
        b.wait_for("run: evilgui9-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI9 guest killed in WM_DRAWITEM")
        print("ok: run evilgui9-pe.exe killed inside "
              "WM_DRAWITEM")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI9 crash")
        print("ok: compat layer alive after the GUI9 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト 6 (evilgui6-pe.exe) ---
        # WM_HSCROLL の処理中にアドレス 0 へ書く。新しい
        # スクロール通知の経路の中で落ちてもゲストだけ
        # が終わること。
        b.send("run evilgui6-pe.exe")
        b.wait_for("evil6: ready", 20, "evil GUI6 started")
        click_at(surf_x + 300, surf_y + 50)
        b.wait_for("evil6: scroll", 20,
                   "evil GUI6 saw WM_HSCROLL")
        b.wait_for("run: evilgui6-pe.exe: guest killed "
                   "(fault, sandbox)", 25,
                   "evil GUI6 guest killed in WM_HSCROLL")
        print("ok: run evilgui6-pe.exe killed inside "
              "WM_HSCROLL")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI6 crash")
        print("ok: compat layer alive after the GUI6 crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 GUI ゲスト (evilgui-pe.exe) ---
        # WndProc が WM_CREATE でアドレス 0 に書く。WndProc
        # 呼び出しの最中でもゲストだけが終わること。
        b.send("run evilgui-pe.exe")
        b.wait_for("run: evilgui-pe.exe: guest killed "
                   "(fault, sandbox)", 20,
                   "evil GUI guest killed in WndProc")
        print("ok: run evilgui-pe.exe killed inside WndProc")
        b.wait_for("prismos> ", 20, "shell prompt")
        b.send("run hello.elf")
        b.wait_for("compat: hello.elf exited with code 0.", 20,
                   "compat still works after the GUI crash")
        print("ok: compat layer alive after the GUI crash")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- Mach-O ゲスト (hello.macho) ---
        # LC_MAIN の入口から走り、あいさつを出して終了コード
        # 42 で終わる。
        b.send("compat info hello.macho")
        b.wait_for("Mach-O 64-bit x86-64, type EXECUTE, entry 0x100000000",
                   20, "compat info macho header")
        b.wait_for("segments: 1", 20, "compat info macho segments")
        print("ok: compat info hello.macho")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run hello.macho")
        b.wait_for("Hello from Mach-O guest!", 20,
                   "Mach-O guest greeting")
        b.wait_for("compat: hello.macho exited with code 42.", 20,
                   "Mach-O guest exit code 42")
        print("ok: run hello.macho (Mach-O loader)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- .app バンドル (Hello.app) ---
        # バンドル内の Contents/MacOS/Hello を探して走らせる。
        b.send("run Hello.app")
        b.wait_for("Hello from Mach-O guest!", 20,
                   ".app guest greeting")
        b.wait_for("compat: Hello.app exited with code 42.",
                   20, ".app guest exit code 42")
        print("ok: run Hello.app (.app bundle)")
        b.wait_for("prismos> ", 20, "shell prompt")

        # --- 細工 ELF の回帰 (サンドボックスの穴埋め) ---
        b.send("run evil2.elf")
        b.wait_for("segment address outside user space", 20,
                   "kernel-half segment rejected")
        print("ok: run evil2.elf rejected (vaddr validation)")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run evil3.elf")
        b.wait_for("image collides with the guest stack area", 20,
                   "stack collision rejected")
        print("ok: run evil3.elf rejected (stack collision)")
        b.wait_for("prismos> ", 20, "shell prompt")

        b.send("run")
        b.wait_for("Usage: run <file> [args...]", 20, "run usage")
        print("ok: run with no argument shows usage")
        b.wait_for("prismos> ", 20, "shell prompt")

        # QEMU が生きていて、シェルがまだ動くこと。
        b.send("ver")
        b.wait_for("PrismOS version 27H1", 20, "shell still alive")
        print("ok: shell still alive after the guest runs")
    except CompatTestFailure as e:
        print("MISSING: %s" % e)
        failures.append(str(e))
    finally:
        b.stop()
    if failures:
        print("BOOT LOG (%s):" % LOG)
        try:
            with open(LOG, "rb") as f:
                sys.stdout.write(f.read().decode("utf-8", "replace"))
        except OSError:
            pass
        print("COMPAT TEST FAILED")
        return 1
    # デバッグログの例外チェック。サンドボックスの検証では
    # 悪意ゲストのページフォルト (0xe) が 1 回だけ起きて
    # 処理されるのが正常。それ以外の例外 (特に二重フォルト
    # 0x8 とトリプルフォルト) があれば失敗とする。
    # 段階 C5 の SEH ゲストはゼロ除算 (0x0) も意図的に
    # 起こして捕捉を検証するため、リング 3 (cpl=3) の
    # 0x0 だけは次の行の文脈とあわせて許可する。
    try:
        with open(DEBUG_LOG, "rb") as f:
            dbg = f.read().decode("utf-8", "replace")
        bad = []
        lines = dbg.splitlines()
        for i, line in enumerate(lines):
            if "Triple fault" in line:
                bad.append(line)
            elif "check_exception" in line and "new 0xe" not in line:
                if ("new 0x0" in line and i + 1 < len(lines)
                        and "cpl=3" in lines[i + 1]):
                    continue
                bad.append(line)
        if bad:
            print("MISSING: unexpected exception in QEMU debug log:")
            for line in bad[:5]:
                print("  " + line)
            print("COMPAT TEST FAILED")
            return 1
    except OSError:
        pass
    print("COMPAT TEST PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
