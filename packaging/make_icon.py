#!/usr/bin/env python3
"""Generate the 48x48 icon embedded in the SMDH (and therefore the CIA).

Standard library only, deterministic bytes: the icon is a build input, so it
must not depend on a PIL install or on the machine it runs on.

Usage: python packaging/make_icon.py [output.png]
"""
from __future__ import annotations

import struct
import sys
import zlib

SIZE = 48


def build_png() -> bytes:
    rows = []
    for y in range(SIZE):
        row = bytearray([0])  # PNG filter type 0
        for x in range(SIZE):
            r, g, b = 16, 22, 48  # dark navy field
            if abs((x + y) - 46) < 5:  # cyan diagonal band
                r, g, b = 64, 200, 220
            if abs(x - 24) + abs(y - 24) < 9:  # amber diamond
                r, g, b = 240, 190, 70
            if abs(x - 24) + abs(y - 24) < 4:  # dark inner diamond
                r, g, b = 20, 26, 52
            row += bytes((r, g, b))
        rows.append(bytes(row))

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    ihdr = struct.pack(">IIBBBBB", SIZE, SIZE, 8, 2, 0, 0, 0)
    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", ihdr)
        + chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
        + chunk(b"IEND", b"")
    )


def main(argv: list[str]) -> int:
    out = argv[1] if len(argv) > 1 else "dqix3ds-icon.png"
    png = build_png()
    with open(out, "wb") as handle:
        handle.write(png)
    print(f"wrote {out} ({len(png)} bytes)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
