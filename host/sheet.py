#!/usr/bin/env python3
"""Tile PPM frames into one enlarged PNG. No dependencies.
usage: sheet.py out.png columns scale frame.ppm..."""
import sys, zlib, struct

out, cols, scale, files = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4:]
W, H, GAP = 64, 32, 6
rows = (len(files) + cols - 1) // cols
w, h = cols * (W * scale + GAP), rows * (H * scale + GAP)
img = [bytearray(b"\x38" * (w * 3)) for _ in range(h)]
for n, f in enumerate(files):
    px = open(f, "rb").read()[-W * H * 3:]
    ox, oy = (n % cols) * (W * scale + GAP), (n // cols) * (H * scale + GAP)
    for y in range(H):
        line = bytearray()
        for x in range(W):
            line += px[(y * W + x) * 3:(y * W + x) * 3 + 3] * scale
        for k in range(scale):
            img[oy + y * scale + k][ox * 3:(ox + W * scale) * 3] = line
raw = b"".join(b"\0" + bytes(r) for r in img)
chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
open(out, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                      + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))
