"""Turns raw frames from sim into a PNG contact sheet that looks like the panel.

    sheet.py frames.rgb out.png [columns] [pixel size]

Applies the library's CIE brightness curve at 10 bits, then converts the light
output back to sRGB, so dark tones and banding show up as they would on LEDs.
"""
import struct
import sys
import zlib

W, H = 64, 32


def led(v):
    level = v / 255 * 100
    y = level / 902.3 if level <= 8 else ((level + 16) / 116) ** 3
    y = round(y * 1023) / 1023
    s = 12.92 * y if y <= 0.0031308 else 1.055 * y ** (1 / 2.4) - 0.055
    return round(s * 255)


LUT = [led(v) for v in range(256)]


def main():
    data = open(sys.argv[1], "rb").read()
    columns = int(sys.argv[3]) if len(sys.argv) > 3 else 3
    size = int(sys.argv[4]) if len(sys.argv) > 4 else 8
    frame_bytes = W * H * 3
    frames = [data[i:i + frame_bytes] for i in range(0, len(data), frame_bytes)]
    gap = 6
    cell_w, cell_h = W * size + gap, H * size + gap
    rows = -(-len(frames) // columns)
    width, height = columns * cell_w, rows * cell_h
    image = bytearray(b"\x30" * (width * height * 3))
    for n, frame in enumerate(frames):
        ox, oy = n % columns * cell_w, n // columns * cell_h
        for y in range(H):
            line, dim = bytearray(), bytearray()
            for x in range(W):
                i = (y * W + x) * 3
                lit = bytes(LUT[c] for c in frame[i:i + 3])
                line += lit * (size - 1) + bytes(c // 3 for c in lit)
            dim = bytes(c // 3 for c in line)
            for sub in range(size):
                at = ((oy + y * size + sub) * width + ox) * 3
                image[at:at + len(line)] = line if sub < size - 1 else dim
    raw = b"".join(b"\0" + image[y * width * 3:(y + 1) * width * 3] for y in range(height))

    def chunk(tag, body):
        return struct.pack(">I", len(body)) + tag + body + struct.pack(">I", zlib.crc32(tag + body))

    with open(sys.argv[2], "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw, 6)) + chunk(b"IEND", b""))


main()
