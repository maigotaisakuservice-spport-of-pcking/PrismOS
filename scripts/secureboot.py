#!/usr/bin/env python3
"""PrismOS Secure Boot signing (self-signed).

Chain of trust:
  firmware db (our certificate, enrolled by the user)
    -> BOOTX64.EFI signed with our key (sbsign)
      -> limine.conf verified against the BLAKE2b hash enrolled
         into BOOTX64.EFI (limine enroll-config)
        -> kernel verified against the BLAKE2b hash appended to
           kernel_path in limine.conf

Commands:
  genkey    create the signing key + certificate (once).
            Private key: scripts/secureboot-private-key.pem
            (gitignored, never commit). Certificate:
            certs/prismos-secureboot.crt / .cer (committed,
            users enroll the .cer into firmware db).
  prepare   generate a limine.conf with the kernel hash, enroll
            its hash into the EFI binary, and sign it.
            Without the private key the EFI binary is enrolled
            but left unsigned, with a loud warning; such images
            boot only with Secure Boot off.
  verify    check an EFI binary signature against our cert.

Prerequisites: openssl, sbsign/sbverify (sbsigntool package).
Note: host packages vanish when the dev VM is replaced;
reinstall sbsigntool if sbsign is missing.
"""

import argparse
import hashlib
import os
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KEY = os.path.join(ROOT, "scripts", "secureboot-private-key.pem")
CERT_PEM = os.path.join(ROOT, "certs", "prismos-secureboot.crt")
CERT_DER = os.path.join(ROOT, "certs", "prismos-secureboot.cer")


def run(cmd, what):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        print("FAIL: %s\n%s%s" % (what, r.stdout, r.stderr))
        return False
    return True


def blake2b(path):
    h = hashlib.blake2b(digest_size=64)
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def genkey():
    if os.path.exists(KEY):
        print("key already exists: %s (refusing to overwrite)" % KEY)
        return 1
    os.makedirs(os.path.dirname(CERT_PEM), exist_ok=True)
    if not run(["openssl", "req", "-new", "-x509", "-newkey", "rsa:2048",
                "-keyout", KEY, "-out", CERT_PEM, "-nodes",
                "-days", "3650", "-subj", "/CN=PrismOS Secure Boot/",
                "-addext", "basicConstraints=critical,CA:FALSE",
                "-addext", "keyUsage=critical,digitalSignature",
                "-addext", "extendedKeyUsage=codeSigning"], "openssl req"):
        return 1
    os.chmod(KEY, 0o600)
    if not run(["openssl", "x509", "-in", CERT_PEM, "-outform", "DER",
                "-out", CERT_DER], "openssl x509 DER"):
        return 1
    print("created key (keep secret, gitignored): %s" % KEY)
    print("created certificate: %s" % CERT_PEM)
    print("created enrollment file: %s" % CERT_DER)
    return 0


def prepare(args):
    # 1. limine.conf with the kernel BLAKE2b hash appended.
    khash = blake2b(args.kernel)
    with open(args.conf_in) as f:
        conf = f.read()
    out_lines = []
    for line in conf.splitlines():
        stripped = line.strip()
        if stripped.startswith("kernel_path:") and "#" not in stripped:
            line = line.rstrip() + "#" + khash
        out_lines.append(line)
    conf_out = "\n".join(out_lines) + "\n"
    with open(args.conf_out, "w") as f:
        f.write(conf_out)

    # 2. Enroll the config hash into a copy of the EFI binary.
    shutil.copyfile(args.efi_in, args.efi_out)
    chash = blake2b(args.conf_out)
    if not run([args.limine_bin, "enroll-config", "--quiet",
                args.efi_out, chash], "limine enroll-config"):
        return 1

    # 3. Sign, if the private key is available.
    if os.path.exists(KEY) and os.path.exists(CERT_PEM):
        if not shutil.which("sbsign"):
            print("FAIL: sbsign not found (install sbsigntool)")
            return 1
        signed = args.efi_out + ".signed"
        if not run(["sbsign", "--key", KEY, "--cert", CERT_PEM,
                    "--output", signed, args.efi_out], "sbsign"):
            return 1
        os.replace(signed, args.efi_out)
        if not run(["sbverify", "--cert", CERT_PEM, args.efi_out],
                   "sbverify"):
            return 1
        print("secureboot: signed %s (config+kernel hash enrolled)"
              % os.path.basename(args.efi_out))
    else:
        print("WARNING: no signing key (%s); %s is UNSIGNED and "
              "will not boot with Secure Boot on"
              % (KEY, os.path.basename(args.efi_out)))
    return 0


def verify(args):
    if not run(["sbverify", "--cert", CERT_PEM, args.efi], "sbverify"):
        return 1
    print("signature OK: %s" % args.efi)
    return 0


def main():
    p = argparse.ArgumentParser(description="PrismOS Secure Boot signing")
    sub = p.add_subparsers(dest="cmd", required=True)
    sub.add_parser("genkey")
    pp = sub.add_parser("prepare")
    pp.add_argument("--kernel", required=True)
    pp.add_argument("--conf-in", required=True)
    pp.add_argument("--conf-out", required=True)
    pp.add_argument("--efi-in", required=True)
    pp.add_argument("--efi-out", required=True)
    pp.add_argument("--limine-bin", required=True)
    pv = sub.add_parser("verify")
    pv.add_argument("efi")
    args = p.parse_args()
    if args.cmd == "genkey":
        return genkey()
    if args.cmd == "prepare":
        return prepare(args)
    return verify(args)


if __name__ == "__main__":
    sys.exit(main())
