#!/usr/bin/env python3
# make_icns.py <out.icns> <png>...: a macOS icon file (.icns) from square PNGs, without iconutil (so Linux and CI make
# it too). Each PNG goes in whole as the entry for its size; macOS scales the sizes left out from the nearest one.
#   make_icns.py ROTKXbox.icns icon_256.png icon_1024.png
import struct
import sys

# a PNG's width (= height) -> the entries that take it: (type, size in pixels), the @2x ones as their pixel size
KINDS = {
    16: [b"icp4"], 32: [b"icp5", b"ic11"], 64: [b"icp6", b"ic12"], 128: [b"ic07"],
    256: [b"ic08", b"ic13"], 512: [b"ic09", b"ic14"], 1024: [b"ic10"],
}


def png_size(data, name):
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        sys.exit(f"make_icns: {name} isn't a PNG")
    w, h = struct.unpack(">II", data[16:24])
    if w != h or w not in KINDS:
        sys.exit(f"make_icns: {name} is {w}x{h}; it must be square, 16 to 1024 pixels in powers of two")
    return w


def main():
    if len(sys.argv) < 3:
        sys.exit("usage: make_icns.py <out.icns> <png>...")
    entries = {}
    for name in sys.argv[2:]:
        with open(name, "rb") as f:
            data = f.read()
        for kind in KINDS[png_size(data, name)]:
            entries[kind] = data
    body = b"".join(kind + struct.pack(">I", 8 + len(d)) + d for kind, d in sorted(entries.items()))
    with open(sys.argv[1], "wb") as f:
        f.write(b"icns" + struct.pack(">I", 8 + len(body)) + body)


main()
