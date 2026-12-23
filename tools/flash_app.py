#!/usr/bin/env python3
"""Writes an app image in a single esptool session.

Steps: connect, read and show the device's partition table, check that there
is an app partition at the target address and that it is large enough, then
write, verify by MD5 and restart. If the target does not fit, nothing is
written.

One session has to do because some USB passthroughs (e.g. Parallels) stay silent
after the end of an esptool session until the device is reconnected.

Usage (with the venv that has esptool 4.x installed):
  flash_app.py --image build/spulwart.bin [--offset 0x200000] [--port /dev/ttyACM0]
               [--wait-serial-hash <16 hex>] [--dry-run]
  flash_app.py --full firmware/build [...]   # own layout: bootloader, table,
                                             # otadata, app; erases 0x9000-0x20000

--wait-serial-hash waits until an Espressif device with this hash
(sha256 of the USB serial number, first 16 characters) is newly connected.
This way the serial number itself is not written down anywhere.
"""
import argparse
import glob
import hashlib
import os
import struct
import sys
import time

from esptool.cmds import detect_chip

PT_OFFSET = 0x8000
PT_SIZE = 0xC00
TYPES = {0: "app", 1: "data"}


def wait_for_attach(serial_hash, timeout):
    def current():
        for d in glob.glob("/sys/bus/usb/devices/*"):
            try:
                if open(f"{d}/idVendor").read().strip() != "303a":
                    continue
                serial = open(f"{d}/serial", "rb").read().strip()
            except OSError:
                continue
            if hashlib.sha256(serial + b"\n").hexdigest()[:16] != serial_hash and \
               hashlib.sha256(serial).hexdigest()[:16] != serial_hash:
                continue
            ttys = glob.glob(f"{d}/*:1.0/tty/*")
            if ttys:
                return open(f"{d}/devnum").read().strip(), "/dev/" + os.path.basename(ttys[0])
        return None, None

    old, _ = current()
    print(f"{time.strftime('%T')} waiting for the device to be reconnected (up to {timeout} s)", flush=True)
    end = time.time() + timeout
    while time.time() < end:
        devnum, tty = current()
        if devnum is not None and devnum != old:
            time.sleep(2)  # udev sets the permissions
            print(f"{time.strftime('%T')} connected as {tty}", flush=True)
            return tty
        time.sleep(1)
    sys.exit("Timeout: the device was not reconnected")


def parse_table(raw):
    parts = []
    for i in range(0, len(raw), 32):
        e = raw[i:i + 32]
        magic, ptype, subtype, offset, size = struct.unpack_from("<HBBII", e)
        if magic != 0x50AA:
            break
        label = e[12:28].split(b"\0")[0].decode(errors="replace")
        parts.append((label, ptype, subtype, offset, size))
    return parts


def write_verified(esp, data, offset, name):
    block = esp.FLASH_WRITE_SIZE
    blocks = (len(data) + block - 1) // block
    esp.flash_begin(blocks * block, offset)
    for seq in range(blocks):
        chunk = data[seq * block:(seq + 1) * block].ljust(block, b"\xff")
        esp.flash_block(chunk, seq)
        if seq % 16 == 0 or seq == blocks - 1:
            print(f"\r  {name}: written {min((seq + 1) * block, len(data)) * 100 // len(data)} %",
                  end="", flush=True)
    print()
    got = esp.flash_md5sum(offset, len(data))
    want = hashlib.md5(data).hexdigest()
    if got != want:
        sys.exit(f"{name}: MD5 does not match ({got} instead of {want})")
    print(f"  {name}: MD5 checked, correct.")


def load_full(build):
    """Reads the build's flash_args and checks the parts before the device is touched."""
    lines = open(os.path.join(build, "flash_args")).read().split("\n")
    if "--flash-mode dio" not in lines[0] or "--flash-size 16MB" not in lines[0]:
        sys.exit(f"Unerwartete Flash-Parameter: {lines[0]}")
    segs = []
    for ln in lines[1:]:
        if ln.strip():
            off, rel = ln.split()
            segs.append((int(off, 0), rel, open(os.path.join(build, rel), "rb").read()))
    byoff = {o: (r, d) for o, r, d in segs}
    if set(byoff) != {0x0, PT_OFFSET, 0x19000, 0x20000}:
        sys.exit(f"Unerwartete Segmente: {[hex(o) for o in byoff]}")
    if byoff[0x0][1][0] != 0xE9 or byoff[0x20000][1][0] != 0xE9:
        sys.exit("Bootloader or app is not an ESP image")
    if byoff[0x0][1][2] != 0x02 or byoff[0x0][1][3] != 0x4F:
        sys.exit("Bootloader header does not match DIO / 80 MHz / 16 MB")
    parts = parse_table(byoff[PT_OFFSET][1])
    app = [p for p in parts if p[3] == 0x20000 and p[1] == 0]
    if not app or app[0][4] < len(byoff[0x20000][1]):
        sys.exit("The new partition table has no matching app partition at 0x20000")
    return segs, parts


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--image")
    ap.add_argument("--offset", default="0x200000")
    ap.add_argument("--full", metavar="BUILD_DIR",
                    help="write bootloader, partition table, otadata and app from BUILD_DIR; "
                         "first erases 0x9000-0x20000 (old NVS, license and otadata data)")
    ap.add_argument("--port", default="/dev/ttyACM0")
    ap.add_argument("--baud", type=int, default=921600)
    ap.add_argument("--wait-serial-hash")
    ap.add_argument("--timeout", type=int, default=900)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    if args.full:
        return main_full(args)
    if not args.image:
        sys.exit("give --image or --full")

    offset = int(args.offset, 0)
    image = open(args.image, "rb").read()
    if image[0] != 0xE9:
        sys.exit("This is not an ESP app image (first byte is not 0xE9)")
    print(f"Image: {os.path.basename(args.image)}, {len(image)} bytes, "
          f"sha256 {hashlib.sha256(image).hexdigest()[:16]}")

    port = wait_for_attach(args.wait_serial_hash, args.timeout) if args.wait_serial_hash else args.port

    esp = detect_chip(port, 115200)
    esp = esp.run_stub()
    esp.change_baud(args.baud)
    esp.flash_spi_attach(0)
    esp.flash_set_parameters(16 * 1024 * 1024)

    parts = parse_table(esp.read_flash(PT_OFFSET, PT_SIZE))
    print("Partition table of the device:")
    for label, ptype, subtype, poff, psize in parts:
        print(f"  {label:<10} {TYPES.get(ptype, hex(ptype)):<5} 0x{subtype:02x}  "
              f"0x{poff:06x}  {psize // 1024:>6} KB")
    target = [p for p in parts if p[3] == offset]
    if not target or target[0][1] != 0:
        esp.hard_reset()
        sys.exit(f"Aborted: there is no app partition at 0x{offset:x}. Nothing written.")
    if target[0][4] < len(image):
        esp.hard_reset()
        sys.exit(f"Aborted: partition {target[0][0]} is too small. Nothing written.")
    print(f"Target: {target[0][0]} at 0x{offset:x}")
    if args.dry_run:
        print("Only checked (--dry-run), nothing written.")
        esp.hard_reset()
        return

    write_verified(esp, image, offset, "App")
    esp.hard_reset()
    print("Restart triggered.")


def main_full(args):
    segs, newparts = load_full(args.full)
    for off, rel, data in segs:
        print(f"  0x{off:06x}  {rel:<40} {len(data):>8} bytes  sha256 {hashlib.sha256(data).hexdigest()[:16]}")
    print("Neue Partitionstabelle:")
    for label, ptype, subtype, poff, psize in newparts:
        print(f"  {label:<10} {TYPES.get(ptype, hex(ptype)):<5} 0x{subtype:02x}  0x{poff:06x}  {psize // 1024:>6} KB")

    port = wait_for_attach(args.wait_serial_hash, args.timeout) if args.wait_serial_hash else args.port
    esp = detect_chip(port, 115200)
    # With flash encryption or secure boot, a plaintext bootloader would make the device
    # unbootable: write nothing in that case.
    if esp.get_flash_encryption_enabled() or esp.get_secure_boot_enabled():
        sys.exit("Aborted: flash encryption or secure boot is active. Nothing written.")
    esp = esp.run_stub()
    esp.change_baud(args.baud)
    esp.flash_spi_attach(0)
    esp.flash_set_parameters(16 * 1024 * 1024)

    print("Partition table of the device (before):")
    for label, ptype, subtype, poff, psize in parse_table(esp.read_flash(PT_OFFSET, PT_SIZE)):
        print(f"  {label:<10} {TYPES.get(ptype, hex(ptype)):<5} 0x{subtype:02x}  0x{poff:06x}  {psize // 1024:>6} KB")
    if args.dry_run:
        print("Only checked (--dry-run), nothing written.")
        esp.hard_reset()
        return

    # Order: erase first and write the app, bootloader last. If it aborts midway, the
    # old bootloader still boots (it reads the same table at 0x8000).
    print("Erasing 0x9000-0x20000 (new NVS, otadata, phy_init) ...", flush=True)
    esp.erase_region(0x9000, 0x20000 - 0x9000)
    order = {0x20000: 0, 0x19000: 1, PT_OFFSET: 2, 0x0: 3}
    for off, rel, data in sorted(segs, key=lambda s: order[s[0]]):
        write_verified(esp, data, off, os.path.basename(rel))
    esp.hard_reset()
    print("Everything written and checked, restart triggered.")


if __name__ == "__main__":
    main()
