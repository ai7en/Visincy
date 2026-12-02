#!/usr/bin/env python3
"""Generate placeholder LiveArea assets as 8-bit INDEXED PNGs (the Vita
refuses truecolor PNGs in sce_sys). No third-party deps."""
import struct, zlib, sys, os

def png(path, w, h, pixel, palette):
    raw = b''.join(b'\x00' + bytes(pixel(x, y) for x in range(w)) for y in range(h))
    def chunk(t, d):
        c = struct.pack('>I', len(d)) + t + d
        return c + struct.pack('>I', zlib.crc32(t + d) & 0xffffffff)
    out = b'\x89PNG\r\n\x1a\n'
    out += chunk(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 3, 0, 0, 0))
    out += chunk(b'PLTE', b''.join(bytes(c) for c in palette))
    out += chunk(b'IDAT', zlib.compress(raw, 9))
    out += chunk(b'IEND', b'')
    os.makedirs(os.path.dirname(path), exist_ok=True)
    open(path, 'wb').write(out)

PAL = [(18, 20, 28), (52, 84, 150), (110, 170, 255), (230, 232, 240)]

def icon(x, y):  # cloud-ish blob + arrows on a dark tile
    cx, cy = 64, 56
    if (x - cx) ** 2 + (y - cy) ** 2 < 34 ** 2 or (x - 40) ** 2 + (y - 66) ** 2 < 24 ** 2 or (x - 92) ** 2 + (y - 66) ** 2 < 22 ** 2:
        return 2
    if 40 < x < 88 and 66 < y < 90:
        return 2
    if 56 <= x <= 72 and 96 <= y <= 118:
        return 3
    return 1 if (x // 16 + y // 16) % 2 else 0

def bg(x, y):
    return 1 if (y * 4 // 500) % 2 == 0 else 0

def startup(x, y):
    return 2 if abs(x - 140) + abs(y - 79) < 50 else 0

root = sys.argv[1] if len(sys.argv) > 1 else 'sce_sys'
png(f'{root}/icon0.png', 128, 128, icon, PAL)
png(f'{root}/livearea/contents/bg0.png', 840, 500, bg, PAL)
png(f'{root}/livearea/contents/startup.png', 280, 158, startup, PAL)
print('assets written to', root)
