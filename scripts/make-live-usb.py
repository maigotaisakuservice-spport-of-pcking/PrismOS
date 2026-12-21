#!/usr/bin/env python3
r"""PrismOS Live USB image builder.

Builds the Live boot (USB) image as a real hybrid disk image
that boots both ways a USB stick is booted by firmware:

  - Legacy BIOS: firmware loads the first sector (MBR) and
    runs its boot code. The MBR carries the Limine BIOS boot
    code (installed with `limine bios-install`), which finds
    limine-bios.sys on the boot partition and starts it.
  - UEFI: firmware falls back to \EFI\BOOT\BOOTX64.EFI on a
    FAT partition of the removable medium. The same boot
    partition holds that file, so the same image serves both.

Why MBR partitions and not GPT: the legacy path needs real
boot code in sector 0 and an ordinary partition table that
old firmware accepts as a hard disk. A GPT disk only has a
protective MBR, and some older firmware refuses to treat
such a stick as a bootable hard disk at all. UEFI does not
require GPT here: the fallback boot file is looked up on
any FAT partition of a removable medium, MBR included.
The layout follows scripts/make-disk.py, whose BIOS half is
already proven by the VM disk image:

  disk: 128MB = 262144 sectors
  P1: start 2048, 64MB, type 0x0E (FAT16 LBA), bootable:
      limine-bios.sys, limine.conf, boot/prismos.elf,
      EFI/BOOT/BOOTX64.EFI, NOTICE.txt, licenses/
      (64MB: the kernel is about 14MB, and the ISO payload
      plus headroom for kernel growth fits easily; the size
      also keeps mformat on FAT16, well inside its range)
  P2: start 133120, the rest (about 63MB), type 0x83:
      an empty PRISMFS file system, same as the installed
      disk layout. Attached as a hard disk, the kernel uses
      it as its data partition; booted over USB mass
      storage, the kernel does not claim the stick as its
      disk and the live session runs from RAM instead.

This replaces the old live-usb recipe, which simply copied
the CD ISO. That ISO's MBR is protective-only (no boot
code), so on real hardware whose firmware boots a USB
stick as a hard disk through the legacy path, it could
never start. The CD ISO itself is unchanged and keeps its
own El Torito boot paths.

Usage: python3 scripts/make-live-usb.py [--disk PATH]
  (exit code 0 = done; needs qemu-img, mtools, Limine)
"""

import argparse
import os
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
KERNEL = os.path.join(ROOT, "build", "kernel.elf")
LIMINE_CONF = os.path.join(ROOT, "build", "limine-signed.conf")
LIMINE_EFI_SIGNED = os.path.join(ROOT, "build", "BOOTX64.EFI")
SECUREBOOT_CERT = os.path.join(ROOT, "certs", "prismos-secureboot.cer")
LIMINE_BIN = os.path.join(ROOT, "build", "limine", "limine")
LIMINE_BIOS_SYS = os.path.join(ROOT, "build", "limine", "limine-bios.sys")
LIMINE_EFI = os.path.join(ROOT, "build", "limine", "BOOTX64.EFI")
LIMINE_LICENSE = os.path.join(ROOT, "build", "limine", "LICENSE")
NOTO_LICENSE = os.path.join(ROOT, "assets", "NotoSansCJK-LICENSE.txt")
NOTICE = os.path.join(ROOT, "NOTICE.txt")
DEFAULT_DISK = os.path.join(ROOT, "build", "prismos-live-usb.img")

DISK_SECTORS = 262144  # 128MB
BOOT_START = 2048
BOOT_SECTORS = 131072  # 64MB
DATA_START = BOOT_START + BOOT_SECTORS  # 133120
DATA_SECTORS = DISK_SECTORS - DATA_START  # 129024


class UsbBuildFailure(Exception):
    pass


def run(cmd, what):
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode != 0:
        raise UsbBuildFailure("%s failed: %s%s" % (what, r.stdout, r.stderr))
    return r


def main():
    parser = argparse.ArgumentParser(description="PrismOS Live USB builder")
    parser.add_argument("--disk", default=DEFAULT_DISK)
    args = parser.parse_args()
    disk = args.disk
    # Secure Boot: signed BOOTX64.EFI + hash-enrolled config.
    r = subprocess.run([sys.executable,
                        os.path.join(ROOT, "scripts", "secureboot.py"),
                        "prepare", "--kernel", KERNEL,
                        "--conf-in", os.path.join(ROOT, "limine.conf"),
                        "--conf-out", LIMINE_CONF,
                        "--efi-in", os.path.join(ROOT, "build", "limine",
                                                 "BOOTX64.EFI"),
                        "--efi-out", LIMINE_EFI_SIGNED,
                        "--limine-bin", LIMINE_BIN])
    if r.returncode != 0:
        print("MISSING: secureboot prepare failed")
        return 1
    for path in (KERNEL, LIMINE_CONF, LIMINE_BIN, LIMINE_BIOS_SYS,
                 LIMINE_EFI, LIMINE_LICENSE, NOTO_LICENSE, NOTICE):
        if not os.path.exists(path):
            print("MISSING: %s not found (run `make` first)" % path)
            return 1

    fat_img = os.path.join(ROOT, "build", "prism-live-fat.img")
    try:
        os.unlink(disk)
    except OSError:
        pass
    try:
        os.unlink(fat_img)
    except OSError:
        pass

    try:
        # 1. Blank 128MB disk.
        run(["qemu-img", "create", "-f", "raw", disk, "128M"], "qemu-img")
        print("usb: created 128MB disk image")

        # 2. FAT16 boot partition image with both boot paths:
        #    limine-bios.sys + limine.conf + kernel for BIOS,
        #    EFI/BOOT/BOOTX64.EFI for UEFI.
        run(["dd", "if=/dev/zero", "of=" + fat_img, "bs=512",
             "count=%d" % BOOT_SECTORS], "dd (FAT image)")
        # Cluster size 8KB (-c 16): the BIOS boot path reads
        # the kernel through the firmware's per-request disk
        # service, so the read count follows the cluster
        # chain. mformat's default here is 1KB clusters
        # (about 14000 reads for the kernel); 8KB cuts that
        # to about 1750 while staying well inside the FAT16
        # cluster-count range (8192 clusters for 64MB).
        run(["mformat", "-i", fat_img, "-T", str(BOOT_SECTORS),
             "-c", "16", "-v", "PRISMBOOT", "::"], "mformat")
        run(["mmd", "-i", fat_img, "::/boot"], "mmd /boot")
        run(["mmd", "-i", fat_img, "::/EFI"], "mmd /EFI")
        run(["mmd", "-i", fat_img, "::/EFI/BOOT"], "mmd /EFI/BOOT")
        run(["mmd", "-i", fat_img, "::/licenses"], "mmd /licenses")
        run(["mcopy", "-i", fat_img, LIMINE_BIOS_SYS,
             "::/limine-bios.sys"], "mcopy limine-bios.sys")
        run(["mcopy", "-i", fat_img, LIMINE_CONF,
             "::/limine.conf"], "mcopy limine.conf")
        run(["mcopy", "-i", fat_img, KERNEL,
             "::/boot/prismos.elf"], "mcopy kernel")
        run(["mcopy", "-i", fat_img, LIMINE_EFI_SIGNED,
             "::/EFI/BOOT/BOOTX64.EFI"], "mcopy BOOTX64.EFI")
        if os.path.exists(SECUREBOOT_CERT):
            run(["mcopy", "-i", fat_img, SECUREBOOT_CERT,
                 "::/EFI/prismos-secureboot.cer"], "mcopy cert")
        run(["mcopy", "-i", fat_img, NOTICE,
             "::/NOTICE.txt"], "mcopy NOTICE")
        run(["mcopy", "-i", fat_img, NOTO_LICENSE,
             "::/licenses/OFL-1.1-Noto.txt"], "mcopy Noto license")
        run(["mcopy", "-i", fat_img, LIMINE_LICENSE,
             "::/licenses/BSD-Limine.txt"], "mcopy Limine license")
        print("usb: boot files copied to FAT partition")

        # 3. Copy the FAT image into the disk at the P1 offset.
        run(["dd", "if=" + fat_img, "of=" + disk, "bs=512",
             "seek=%d" % BOOT_START, "conv=notrunc"], "dd (FAT into disk)")

        # 4. MBR partition table + empty PRISMFS in P2.
        with open(disk, "r+b") as f:
            mbr = bytearray(512)
            mbr[446] = 0x80  # P1 bootable
            mbr[446 + 4] = 0x0E  # FAT16 LBA
            struct.pack_into("<I", mbr, 446 + 8, BOOT_START)
            struct.pack_into("<I", mbr, 446 + 12, BOOT_SECTORS)
            mbr[462 + 4] = 0x83  # P2: data partition
            struct.pack_into("<I", mbr, 462 + 8, DATA_START)
            struct.pack_into("<I", mbr, 462 + 12, DATA_SECTORS)
            mbr[510] = 0x55
            mbr[511] = 0xAA
            f.seek(0)
            f.write(mbr)
            sb = bytearray(512)
            sb[0:8] = b"PRISMFS2"
            struct.pack_into("<I", sb, 8, 2)   # version
            struct.pack_into("<I", sb, 12, 0)  # file count
            struct.pack_into("<I", sb, 16, 10)  # data start
            struct.pack_into("<I", sb, 20, 32)  # sectors per file
            struct.pack_into("<I", sb, 24, DATA_SECTORS)
            f.seek((DATA_START + 1) * 512)
            f.write(sb)
            f.seek((DATA_START + 2) * 512)
            f.write(bytes(512 * 8))  # empty file table
        print("usb: MBR and empty file system written")

        # 5. Install the Limine BIOS boot code into the MBR.
        #    It preserves the partition table (verified below).
        run([LIMINE_BIN, "bios-install", disk], "limine bios-install")

        # 6. Verify: partition table, boot code, PRISMFS magic,
        #    and the boot files of both boot paths.
        with open(disk, "rb") as f:
            mbr = f.read(512)
            if mbr[510] != 0x55 or mbr[511] != 0xAA:
                raise UsbBuildFailure("MBR signature lost")
            if not any(mbr[:440]):
                raise UsbBuildFailure("MBR has no boot code "
                                      "(bios-install did not run?)")
            p1 = mbr[446:462]
            if p1[0] != 0x80 or p1[4] != 0x0E or \
                    struct.unpack("<I", p1[8:12])[0] != BOOT_START:
                raise UsbBuildFailure("boot partition lost")
            p2 = mbr[462:478]
            if p2[4] != 0x83 or \
                    struct.unpack("<I", p2[8:12])[0] != DATA_START:
                raise UsbBuildFailure("data partition lost")
            f.seek((DATA_START + 1) * 512)
            if f.read(8) != b"PRISMFS2":
                raise UsbBuildFailure("file system magic lost")
            f.seek(BOOT_START * 512)
            fat = f.read(512)
            if b"FAT16" not in fat:
                raise UsbBuildFailure("boot partition is not FAT16")
        out = run(["mdir", "-i", "%s@@%d" % (disk, BOOT_START * 512),
                   "::/EFI/BOOT"], "mdir (verify EFI files)").stdout
        if "BOOTX64" not in out:
            raise UsbBuildFailure("BOOTX64.EFI missing on boot partition")
        run(["mdir", "-i", "%s@@%d" % (disk, BOOT_START * 512),
             "::/boot"], "mdir (verify boot files)")
        print("USB BUILD OK: %s" % disk)
        return 0
    except UsbBuildFailure as e:
        print("MISSING: %s" % e)
        return 1
    finally:
        try:
            os.unlink(fat_img)
        except OSError:
            pass


if __name__ == "__main__":
    sys.exit(main())
