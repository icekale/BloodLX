"""Checks lx_inflate.c against Python's zlib: raw DEFLATE and zlib streams, every block type, and corrupt input.

usage: python3 test/inflate_check.py /path/to/inflate_tool   (build it with: clang -std=c17 -O2 -o inflate_tool test/inflate_tool.c native/lx_inflate.c)
"""
import os
import random
import subprocess
import sys
import zlib

tool = sys.argv[1]
passed = failed = 0


def run(mode, data):
    p = subprocess.run([tool, mode], input=data, capture_output=True, timeout=60)
    return p.returncode, p.stdout


def check(label, ok):
    global passed, failed
    if ok:
        passed += 1
    else:
        failed += 1
        print("FAIL", label)


rnd = random.Random(7)
samples = {
    "empty": b"",
    "one byte": b"x",
    "short text": b"the quick brown fox jumps over the lazy dog " * 3,
    "text 200k": (b"".join(b"line %d: %s\n" % (i, rnd.choice([b"alpha", b"beta", b"gamma", b"\xe4\xbd\xa0\xe5\xa5\xbd"])) for i in range(12000))),
    "random 64k": bytes(rnd.getrandbits(8) for _ in range(65536)),
    "zeros 300k": bytes(300000),
}
strategies = {
    "default": zlib.Z_DEFAULT_STRATEGY,
    "fixed": zlib.Z_FIXED,
    "huffman-only": zlib.Z_HUFFMAN_ONLY,
    "rle": zlib.Z_RLE,
}
for name, data in samples.items():
    for level in (0, 1, 6, 9):
        for sname, strat in strategies.items():
            c = zlib.compressobj(level, zlib.DEFLATED, -15, 8, strat)
            raw = c.compress(data) + c.flush()
            rc, out = run("raw", raw)
            check(f"raw {name} level={level} {sname}", rc == 0 and out == data)
            z = zlib.compress(data, level)
            rc, out = run("zlib", z)
            check(f"zlib {name} level={level}", rc == 0 and out == data)

# The output grows no more once it has room for 64 MB, so 60 MB are read and 130 MB never.
for mb, ok in ((60, True), (130, False)):
    rc, out = run("zlib", zlib.compress(bytes(mb << 20), 9))
    check(f"zeros {mb} MB", (rc == 0 and len(out) == mb << 20) if ok else rc != 0)

# Corrupt zlib streams must be refused: the Adler-32 or the code itself catches the change.
blob = zlib.compress(samples["text 200k"], 6)
for _ in range(40):
    i = rnd.randrange(2, len(blob) - 4)
    bad = bytearray(blob)
    bad[i] ^= 1 << rnd.randrange(8)
    rc, _ = run("zlib", bytes(bad))
    check(f"corrupt zlib at {i} refused", rc != 0)

# Truncated input must be refused.
rc, _ = run("zlib", blob[: len(blob) // 2])
check("truncated refused", rc != 0)

print(f"passed {passed}, failed {failed}")
sys.exit(1 if failed else 0)
