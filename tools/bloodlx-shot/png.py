#!/usr/bin/env python3
"""Turns a raw BGRA frame, as bloodlx_shot writes it, into a PNG. Standard library only.

usage: png.py FRAME.bgra WIDTH HEIGHT OUT.png
       png.py --self-test

The frame is tight BGRA8 sRGB rows, the bytes ui.Window.read_pixels gives. The alpha byte is dropped, since the
window is opaque. A frame whose pixels are all one colour is refused: that is a blank page, not a render.
"""
import struct
import sys
import zlib


def chunk(tag: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def to_png(bgra: bytes, width: int, height: int) -> bytes:
    stride = width * 4
    if width <= 0 or height <= 0 or len(bgra) != stride * height:
        raise ValueError(f"frame is {len(bgra)} bytes, not {width} x {height} BGRA")
    if len(set(bgra[i:i + 4] for i in range(0, len(bgra), 4))) < 2:
        raise ValueError("every pixel is one colour: a blank frame")
    rows = bytearray()
    for y in range(height):
        row = bgra[y * stride:(y + 1) * stride]
        rgb = bytearray(3 * width)
        rgb[0::3] = row[2::4]  # red
        rgb[1::3] = row[1::4]  # green
        rgb[2::3] = row[0::4]  # blue
        rows += b"\x00" + rgb  # filter type 0 for each row
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)  # 8-bit RGB
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(bytes(rows), 9)) + chunk(b"IEND", b""))


def self_test() -> None:
    # A 3 x 2 frame: pixel (x, y) has blue x*60, green y*100, red 200, alpha 255 (BGRA order).
    w, h = 3, 2
    bgra = bytearray()
    for y in range(h):
        for x in range(w):
            bgra += bytes([x * 60, y * 100, 200, 255])
    png = to_png(bytes(bgra), w, h)
    assert png[:8] == b"\x89PNG\r\n\x1a\n"
    # Read the chunks back and check the size, the colour type and the pixels.
    pos = 8
    seen = {}
    while pos < len(png):
        (n,) = struct.unpack(">I", png[pos:pos + 4])
        tag = png[pos + 4:pos + 8]
        data = png[pos + 8:pos + 8 + n]
        assert zlib.crc32(tag + data) & 0xFFFFFFFF == struct.unpack(">I", png[pos + 8 + n:pos + 12 + n])[0]
        seen[tag] = data
        pos += 12 + n
    assert struct.unpack(">IIBBBBB", seen[b"IHDR"]) == (w, h, 8, 2, 0, 0, 0)
    raw = zlib.decompress(seen[b"IDAT"])
    assert len(raw) == h * (1 + 3 * w)
    for y in range(h):
        assert raw[y * (1 + 3 * w)] == 0
        for x in range(w):
            at = y * (1 + 3 * w) + 1 + 3 * x
            assert tuple(raw[at:at + 3]) == (200, y * 100, x * 60), (x, y)
    try:
        to_png(bytes([7, 7, 7, 255]) * 4, 2, 2)
    except ValueError:
        pass
    else:
        raise AssertionError("a one-colour frame was accepted")
    print("png.py self-test ok")


def main(argv: list) -> int:
    if argv == ["--self-test"]:
        self_test()
        return 0
    if len(argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    frame, width, height, out = argv[0], int(argv[1]), int(argv[2]), argv[3]
    with open(frame, "rb") as f:
        bgra = f.read()
    with open(out, "wb") as f:
        f.write(to_png(bgra, width, height))
    print(f"{out}: {width} x {height}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
