# Converts display images (480 x 320, RGB565, *.565) to PNG: rgb565_png.py <folder>
import glob, struct, sys, zlib
from concurrent.futures import ProcessPoolExecutor


def convert(f):
    px = struct.unpack('<%dH' % (480 * 320), open(f, 'rb').read())
    raw = b''.join(b'\0' + bytes(c for p in px[y * 480:(y + 1) * 480]
                                 for c in ((p >> 11) * 255 // 31, (p >> 5 & 63) * 255 // 63, (p & 31) * 255 // 31))
                   for y in range(320))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(f[:-4] + '.png', 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', 480, 320, 8, 2, 0, 0, 0))
                                     + ch(b'IDAT', zlib.compress(raw)) + ch(b'IEND', b''))


if __name__ == '__main__':
    with ProcessPoolExecutor() as pool:
        list(pool.map(convert, glob.glob(sys.argv[1] + '/*.565'), chunksize=8))
