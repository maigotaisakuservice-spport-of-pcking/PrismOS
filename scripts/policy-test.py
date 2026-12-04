#!/usr/bin/env python3
"""Policy Editor enforcement test: the admin turns guest
login off in the isolated Policy Editor; on the next boot
the login prompt no longer offers guest, and typing
"guest" is refused by policy (then the machine halts,
as a refused multi-user login does).
"""
import importlib.util
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)


def _load(name, fname):
    spec = importlib.util.spec_from_file_location(
        name, os.path.join(HERE, fname))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


sg = _load("settings_gui_test", "settings-gui-test.py")


class PolicyFailure(Exception):
    pass


def check(cond, what):
    if not cond:
        raise PolicyFailure(what)
    print("ok:", what)


def main():
    os.chdir(os.path.join(HERE, ".."))
    sg.make_disk()
    b = sg.Boot()
    try:
        b.wait_for("prismos> ", 40, "shell prompt")
        b.send("install yes")
        b.wait_for("Installed to disk", 40, "install done")
        b.send("passwd")
        b.wait_for("New PIN (4-16 chars): ", 20, "new PIN prompt")
        b.send("1234")
        b.wait_for("Confirm PIN: ", 20, "confirm prompt")
        b.send("1234")
        b.wait_for("Account set.", 20, "PIN set")
        b.cmd_output("ver")
        b.cmd_output("sync")
        print("ok: installed with admin PIN")
    finally:
        b.stop()

    b = sg.Boot()
    try:
        b.wait_for("PrismOS login", 40, "login screen")
        b.wait_for("PIN: ", 20, "PIN prompt")
        b.send("1234")
        b.wait_for("Welcome to PrismOS.", 30, "admin login")
        # A second user makes the next boot use the
        # multi-user login flow (the guest chip/prompt
        # only exists there). x86 has no `useradd`
        # shell command (ARM only), so add alice from
        # the Settings GUI, as settings-gui-test does.
        b.key("f3", 1.0)
        b.key("tab")
        b.key("tab")  # page 2 = Accounts
        b.key("down")  # [ Add user ] row
        b.key("ret", 0.8)
        b.type_gui("alice")
        b.key("tab")
        b.type_gui("5678")
        b.key("tab")
        b.type_gui("5678")
        b.key("tab")  # role (general)
        b.key("tab")  # [ Add user ] button
        b.key("ret")
        sg.pin_dialog(b)
        b.wait_for("settings: user added alice", 30,
                   "GUI user add")
        check(True, "alice added from the GUI")
        b.key("f1", 1.0)
        # Open the Policy Editor, move to the guest_login
        # row (row 4), toggle it off, and save.
        b.key("ctrl-y", 1.0)
        b.wait_for("policy: isolated app started", 20,
                   "policy editor started")
        for _ in range(4):
            b.key("down", 0.3)
        b.key("right", 0.5)
        b.key("s", 0.5)
        b.wait_for("policy: saved", 20, "policy saved")
        b.key("esc", 1.0)
        out = b.cmd_output("cat settings.txt")
        check("guest_login=off" in out,
              "guest_login=off in settings.txt: %r" % out[:200])
        b.cmd_output("sync")
    finally:
        b.stop()

    b = sg.Boot()
    try:
        b.wait_for("PrismOS login", 40, "login screen")
        # The prompt no longer offers guest: the exact
        # plain form only appears when guest_login is off.
        b.wait_for("User (blank = admin): ", 20,
                   "login prompt without guest")
        b.send("guest")
        b.wait_for("Guest login is disabled by policy.", 20,
                   "guest login refused by policy")
        check(True, "guest login refused on the next boot")
    finally:
        b.stop()
    print("POLICY TEST PASSED")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (PolicyFailure, sg.SettingsGuiTestFailure) as exc:
        print("POLICY TEST FAILED: %s" % exc)
        sys.exit(1)
