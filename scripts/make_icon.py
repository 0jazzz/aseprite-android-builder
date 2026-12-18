#!/usr/bin/env python3
"""Generates simple launcher icon PNGs (no PIL dependency).

Usage: python make_icon.py <output-res-dir>
Writes mipmap-{mdpi,hdpi,xhdpi,xxhdpi,xxxhdpi}/ic_launcher.png and
ic_launcher_round.png: a dark tile with a pixel-art "A".
"""
import os
import struct
import sys
import zlib

GLYPH = [
    "0111110",
    "1000011",
    "1000011",
    "1111111",
    "1000011",
    "1000011",
    "1000011",
]

BG = (0x23, 0x27, 0x33, 255)
FG = (0x7F, 0xDB, 0xCA, 255)


def write_png(path, size):
    glyph_h = len(GLYPH)
    glyph_w = len(GLYPH[0])
    cell = max(1, int(size * 0.55) // glyph_h)
    gw = cell * glyph_w
    gh = cell * glyph_h
    ox = (size - gw) // 2
    oy = (size - gh) // 2

    raw = bytearray()
    for y in range(size):
        raw.append(0)  # filter: none
        gy = (y - oy) // cell if oy <= y < oy + gh else -1
        for x in range(size):
            gx = (x - ox) // cell if ox <= x < ox + gw else -1
            on = gy >= 0 and gx >= 0 and GLYPH[gy][gx] == "1"
            raw.extend(FG if on else BG)

    def chunk(tag, data):
        out = struct.pack(">I", len(data)) + tag + data
        return out + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 1
    res_dir = sys.argv[1]
    sizes = {
        "mdpi": 48,
        "hdpi": 72,
        "xhdpi": 96,
        "xxhdpi": 144,
        "xxxhdpi": 192,
    }
    for density, size in sizes.items():
        out_dir = os.path.join(res_dir, f"mipmap-{density}")
        os.makedirs(out_dir, exist_ok=True)
        write_png(os.path.join(out_dir, "ic_launcher.png"), size)
        write_png(os.path.join(out_dir, "ic_launcher_round.png"), size)
    return 0


if __name__ == "__main__":
    sys.exit(main())
