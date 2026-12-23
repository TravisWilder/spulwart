"""Draws the home screen icon (a spool seen from the side) as PNG, 192x192.
Usage: python3 tools/gen_icon.py  ->  firmware/main/web/icon.png"""
import math, struct, zlib

N, SS = 192, 3
BG, RIM, FIL, HUB = (0x1a, 0x20, 0x27), (0xe8, 0xee, 0xf2), (0x3f, 0xa7, 0xd6), (0x10, 0x14, 0x18)


def color(x, y):
    r = math.hypot(x, y)
    if r > 0.80: return BG
    if r > 0.72: return RIM                       # flange
    if r > 0.40:                                  # wound filament, subtle grooves
        k = 1.0 if int((r - 0.40) * 50) % 2 else 0.86
        return tuple(int(c * k) for c in FIL)
    if r > 0.33: return RIM
    for i in range(3):                            # three spokes
        a = math.radians(90 + 120 * i)
        along, across = x * math.cos(a) - y * math.sin(a), abs(x * math.sin(a) + y * math.cos(a))
        if 0 < along and across < 0.05: return RIM
    return RIM if r < 0.12 and r > 0.06 else HUB


rows = []
for py in range(N):
    row = bytearray([0])
    for px in range(N):
        acc = [0, 0, 0]
        for sy in range(SS):
            for sx in range(SS):
                c = color((px + (sx + .5) / SS) / N * 2 - 1, (py + (sy + .5) / SS) / N * 2 - 1)
                for i in range(3): acc[i] += c[i]
        row += bytes(v // (SS * SS) for v in acc)
    rows.append(bytes(row))
chunk = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', N, N, 8, 2, 0, 0, 0)) + chunk(b'IDAT', zlib.compress(b''.join(rows), 9)) + chunk(b'IEND', b'')
open('firmware/main/web/icon.png', 'wb').write(png)
print(len(png), 'Byte')
