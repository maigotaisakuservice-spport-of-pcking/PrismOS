#!/usr/bin/env python3
"""Prism-V test (110-app program batch 10, stage 1):
the software-emulation VM monitor boots the bundled
demo guest for real - BIOS text output, direct VGA
text-memory writes, an int 13h sector read, keyboard
echo through int 16h, serial output, and a clean
stop. Both the shell commands (prismv info / demo)
and the isolated management app (launcher tile 34)
are exercised.

The app has no default shortcut key (the Ctrl letters
are exhausted), so it is opened from the launcher with
the keyboard: Start button, Down x5 + Right x3 to the
34th tile, Enter.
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


class PrismvFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise PrismvFailure(what)
    print("ok:", what)


def main():
    os.chdir(ROOT)
    b = ai.Boot()
    try:
        b.wait_for("prismos> ", 60)
        w, h, raw = b.screendump("pv-00-shell.ppm")
        win_w = w * 78 // 100
        win_x = (w - win_w) // 2
        avail = h - 48 - 44
        win_h = avail * 72 // 100
        win_y = (avail - win_h) // 2
        cx0 = win_x
        cy0 = win_y + 32

        # Backend report: emulation, with the measured
        # hardware-virtualization result.
        out = b.cmd_output("prismv info")
        check("backend = software emulation" in out,
              "prismv info reports emulation: %r"
              % out[:160])
        check("hardware virtualization vmx=" in out,
              "prismv info reports measured vmx/svm")

        # Headless demo boot through the shell.
        out = b.cmd_output("prismv demo")
        check("prismv-screen: Prism-V demo guest booted."
              in out, "demo guest boots (int 10h output)")
        check("VGA text memory write OK" in out,
              "demo VGA direct write visible")
        check("Sector 2 read via int 13h OK." in out,
              "demo int 13h sector read")
        check("Demo guest done. Halting." in out,
              "demo quits on q")
        check("prismv-guest: PV" in out,
              "demo serial output captured")
        check("prismv: stopped" in out,
              "demo stopped cleanly")

        # Open the management app from the launcher.
        b.mouse_to(550, 776)
        b.mouse_click()
        b.wait_for("launcher: opened", 20)
        for _ in range(5):
            b.key("down", 0.4)
        for _ in range(3):
            b.key("right", 0.4)
        b.key("ret", 1.0)
        b.wait_for("launcher: Prism-V", 20)
        b.wait_for("prismv: opened", 20)
        check(b"guisess: session started for "
              b"app-prismv.elf" in bytes(b.buf) and
              b"prismv: isolated app started" in
              bytes(b.buf),
              "prismv session started")
        time.sleep(1.0)
        w, h, raw = b.screendump("pv-01-open.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 8,
                              cx0 + 900, cy0 + 430)
        check(n > 200,
              "prismv renders list and buttons (%d px)" % n)

        # Create a VM image (copy of the demo) for real.
        b.key("c", 1.0)
        b.wait_for("prismv: created vm-", 30)
        check(True, "VM image created")

        # Start the selected VM and enter the console.
        b.key("ret", 1.0)
        b.wait_for("prismv: started vm-", 30)
        check(True, "VM started from management app")
        time.sleep(2.0)
        w, h, raw = b.screendump("pv-02-console.ppm")
        n = ai.count_whiteish(raw, w, h, cx0 + 8, cy0 + 60,
                              cx0 + 900, cy0 + 560)
        check(n > 200,
              "console shows guest screen (%d px)" % n)

        # Keyboard input reaches the guest; q quits it.
        b.key("a", 0.8)
        b.key("q", 1.0)
        b.wait_for("prismv-guest: PV", 30)
        check(True, "guest received keys and quit on q")

        # Back to the list, stop the VM, leave the app.
        b.key("esc", 1.0)
        b.key("x", 1.0)
        b.wait_for("prismv: stopped", 30)
        check(True, "VM stopped from management app")
        b.key("esc", 1.0)
        out = b.cmd_output("ls")
        check("vm-1.img" in out,
              "created image visible in ls")
        out = b.cmd_output("echo PV_ALIVE")
        check("PV_ALIVE" in out,
              "shell alive after prismv: %r" % out[:120])
        time.sleep(1.0)
        print("PRISMV TEST PASSED")
        return 0
    except (PrismvFailure, ai.Failure) as exc:
        print("PRISMV TEST FAILED: %s" % exc)
        return 1
    finally:
        b.stop()


if __name__ == "__main__":
    sys.exit(main())
