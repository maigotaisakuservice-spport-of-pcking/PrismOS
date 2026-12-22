#!/usr/bin/env python3
"""Secure Boot boot test under OVMF (Secure Boot build).

Two runs against build/prismos.iso:
  1. vars with our certificate enrolled in db + Secure Boot on
     -> PrismOS must reach the shell prompt.
  2. vars with Secure Boot on but WITHOUT our certificate
     -> PrismOS must NOT boot (no shell prompt).

Needs: qemu-system-x86_64, OVMF secboot firmware
(/usr/share/OVMF/OVMF_CODE_4M.secboot.fd + OVMF_VARS_4M.fd),
and virt-firmware (pip install virt-firmware) for vars editing.
Host packages vanish when the dev VM is replaced; reinstall
ovmf / virt-firmware if missing.
"""

import os
import shutil
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "build", "prismos.iso")
CERT = os.path.join(ROOT, "certs", "prismos-secureboot.cer")
CODE = "/usr/share/OVMF/OVMF_CODE_4M.secboot.fd"
VARS_SRC = "/usr/share/OVMF/OVMF_VARS_4M.fd"
QEMU = shutil.which("qemu-system-x86_64") or "qemu-system-x86_64"


def make_vars(dst, enroll):
    guid = "11111111-2222-3333-4444-555555555555"
    cmd = [sys.executable, "-m", "virt.firmware.vars",
           "-i", VARS_SRC, "-o", dst, "--sb"]
    if enroll:
        cmd += ["--set-pk", guid, CERT,
                "--add-kek", guid, CERT,
                "--add-db", guid, CERT]
    else:
        # Secure Boot enforced with vendor keys only: our
        # certificate is absent, so our bootloader is refused.
        cmd += ["--enroll-microsoft"]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print("FAIL: virt-fw-vars\n%s%s" % (r.stdout, r.stderr))
        print("hint: pip install virt-firmware")
        return False
    return True


def boot(vars_path, log_path, wait=45):
    wait = wait * float(os.environ.get("PRISM_TEST_DELAY_SCALE", "1"))
    cmd = [QEMU,
           "-machine", "q35,smm=on",
           "-global", "driver=cfi.pflash01,property=secure,value=on",
           "-drive", "if=pflash,format=raw,readonly=on,file=" + CODE,
           "-drive", "if=pflash,format=raw,file=" + vars_path,
           "-cdrom", ISO, "-m", "512M",
           "-serial", "file:" + log_path,
           "-display", "none", "-no-reboot"]
    err_path = log_path + ".qemu-err"
    err = open(err_path, "wb")
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL,
                            stderr=err)
    deadline = time.time() + wait
    booted = False
    try:
        while time.time() < deadline:
            if os.path.exists(log_path):
                with open(log_path, "rb") as f:
                    data = f.read()
                if b"prismos> " in data:
                    booted = True
                    break
            if proc.poll() is not None:
                break
            time.sleep(1)
    finally:
        proc.kill()
        proc.wait()
        err.close()
    if not booted and os.path.exists(err_path):
        with open(err_path, "rb") as f:
            tail = f.read()[-500:]
        if tail.strip():
            print("qemu stderr tail: %r" % tail)
    return booted


def main():
    for path in (ISO, CERT, CODE, VARS_SRC):
        if not os.path.exists(path):
            print("MISSING: %s" % path)
            return 1
    ok = True
    for name, enroll, expect in (("enrolled", True, True),
                                 ("not-enrolled", False, False)):
        vars_path = os.path.join(ROOT, "build",
                                 "sb-vars-%s.fd" % name)
        log_path = os.path.join(ROOT, "build",
                                "sb-boot-%s.log" % name)
        if os.path.exists(log_path):
            os.unlink(log_path)
        if not make_vars(vars_path, enroll):
            return 1
        booted = boot(vars_path, log_path)
        verdict = "OK" if booted == expect else "NG"
        if booted != expect:
            ok = False
        print("%s: %s booted=%s expected=%s (log: %s)"
              % (verdict, name, booted, expect, log_path))
    print("SECUREBOOT TEST %s" % ("PASSED" if ok else "FAILED"))
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
