#!/usr/bin/env python3
"""Waits for the console to be newly connected (USB serial number recognized by its hash)
and then writes the serial log with an epoch timestamp per line.
Opens the port with DTR/RTS off so that the device is not reset.

Usage (with .cache/venv/bin/python, needs pyserial): serlog_on_attach.py <serial-hash16> <seconds> <output> [timeout]
"""
import glob
import hashlib
import os
import sys
import time

import serial

want, secs, out = sys.argv[1], float(sys.argv[2]), sys.argv[3]
timeout = float(sys.argv[4]) if len(sys.argv) > 4 else 900


def find():
    for d in glob.glob("/sys/bus/usb/devices/*"):
        try:
            if open(f"{d}/idVendor").read().strip() != "303a":
                continue
            if hashlib.sha256(open(f"{d}/serial", "rb").read()).hexdigest()[:16] != want:
                continue
            ttys = glob.glob(f"{d}/*:1.0/tty/*")
            if ttys:
                return open(f"{d}/devnum").read().strip(), "/dev/" + os.path.basename(ttys[0])
        except OSError:
            continue
    return None, None


old, _ = find()
print(time.strftime("%T"), "waiting for the device to be reconnected", flush=True)
end = time.time() + timeout
while time.time() < end:
    devnum, tty = find()
    if devnum is not None and devnum != old:
        break
    time.sleep(1)
else:
    sys.exit("timeout")
time.sleep(2)
print(time.strftime("%T"), "connected, writing", int(secs), "s", flush=True)

s = serial.Serial()
s.port, s.baudrate, s.timeout = tty, 115200, 0.5
s.dtr = False
s.rts = False
s.open()
os.umask(0o077)
stop = time.time() + secs
buf = b""
lines = 0
with open(out, "w") as f:
    while time.time() < stop:
        buf += s.read(4096)
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            f.write(f"{time.time():.3f} {line.decode(errors='replace').rstrip()}\n")
            lines += 1
        f.flush()
print(time.strftime("%T"), "fertig,", lines, "Zeilen", flush=True)
