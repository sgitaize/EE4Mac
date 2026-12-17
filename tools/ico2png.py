"""The largest image of a Windows .ico as PNG (PNG entries as they are, DIB entries
32/24/8/4/1 bpp decoded). No dependencies.

    python tools/ico2png.py in.ico out.png
"""
import struct, sys, zlib

def png(w, h, rgba):
    raw = b''.join(b'\0' + rgba[y * w * 4:(y + 1) * w * 4] for y in range(h))
    ch = lambda t, b: struct.pack('>I', len(b)) + t + b + struct.pack('>I', zlib.crc32(t + b) & 0xffffffff)
    return b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 6, 0, 0, 0)) + ch(b'IDAT', zlib.compress(raw, 9)) + ch(b'IEND', b'')

d = open(sys.argv[1], 'rb').read()
n = struct.unpack_from('<H', d, 4)[0]
ents = []
for i in range(n):
    w, h, cc, _, planes, bpp, size, off = struct.unpack_from('<BBBBHHII', d, 6 + 16 * i)
    ents.append(((w or 256) * (h or 256), bpp, size, off))
_, _, size, off = max(ents)
img = d[off:off + size]
if img[:8] == b'\x89PNG\r\n\x1a\n':
    open(sys.argv[2], 'wb').write(img); sys.exit()
hs, w, h2, _, bpp = struct.unpack_from('<IiiHH', img, 0)
h = h2 // 2
ncol = struct.unpack_from('<I', img, 32)[0] or (1 << bpp if bpp <= 8 else 0)
pal = [img[hs + 4 * k:hs + 4 * k + 4] for k in range(ncol)]
px = hs + 4 * ncol
stride = ((w * bpp + 31) // 32) * 4
mstride = ((w + 31) // 32) * 4
mask = px + stride * h
out = bytearray(w * h * 4)
for y in range(h):
    row = px + (h - 1 - y) * stride
    mrow = mask + (h - 1 - y) * mstride
    for x in range(w):
        if bpp == 32: b, g, r, a = img[row + 4 * x:row + 4 * x + 4]
        elif bpp == 24: b, g, r = img[row + 3 * x:row + 3 * x + 3]; a = 255
        else:
            bit = x * bpp
            v = (img[row + bit // 8] >> (8 - bpp - bit % 8)) & ((1 << bpp) - 1)
            b, g, r = pal[v][:3]; a = 255
        if bpp != 32 and (img[mrow + x // 8] >> (7 - x % 8)) & 1: a = 0
        out[4 * (y * w + x):4 * (y * w + x) + 4] = bytes((r, g, b, a))
open(sys.argv[2], 'wb').write(png(w, h, bytes(out)))
