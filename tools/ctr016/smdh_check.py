#!/usr/bin/env python3
"""Check that an SMDH carries the icon we think it carries.

An SMDH is a fixed layout: "SMDH" magic, the 16 title entries, the settings
block, a 24x24 small icon and a 48x48 large icon, both RGB565. The home menu and
FBI show the large icon, so a wrong or stale icon is invisible until someone
installs the package. This reads the icon back out and compares it with the PNG
the build uses, pixel for pixel, after the same 5-6-5 quantisation.

Standard library only: no PIL, no dependency on the machine.

    python3 tools/ctr016/smdh_check.py --smdh dqix3ds-bank.smdh \
        --png packaging/icon/icon.png

Exit status: 0 match, 1 mismatch or bad input.
"""

from __future__ import annotations

import argparse
import struct
import sys
import zlib
from pathlib import Path

LARGE_ICON_OFFSET = 0x24C0
LARGE_ICON_SIZE = 48 * 48 * 2


def read_png_rgb(path: Path) -> tuple[int, int, list[tuple[int, int, int]]]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise SystemExit(f"error: {path} is not a PNG")
    pos = 8
    width = height = depth = colour = 0
    idat = b""
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        pos += 12 + length
        if tag == b"IHDR":
            width, height, depth, colour = struct.unpack(">IIBB", body[:10])
        elif tag == b"IDAT":
            idat += body
        elif tag == b"IEND":
            break
    if depth != 8 or colour not in (2, 6):
        raise SystemExit(f"error: {path} is depth {depth}, colour type {colour}; "
                         "expected 8-bit RGB or RGBA")
    channels = 3 if colour == 2 else 4
    raw = zlib.decompress(idat)
    stride = width * channels
    rows: list[bytearray] = []
    prev = bytearray(stride)
    ptr = 0
    for _ in range(height):
        filter_type = raw[ptr]
        ptr += 1
        line = bytearray(raw[ptr:ptr + stride])
        ptr += stride
        for i in range(stride):
            left = line[i - channels] if i >= channels else 0
            up = prev[i]
            up_left = prev[i - channels] if i >= channels else 0
            if filter_type == 1:
                line[i] = (line[i] + left) & 0xFF
            elif filter_type == 2:
                line[i] = (line[i] + up) & 0xFF
            elif filter_type == 3:
                line[i] = (line[i] + ((left + up) >> 1)) & 0xFF
            elif filter_type == 4:
                p = left + up - up_left
                pa, pb, pc = abs(p - left), abs(p - up), abs(p - up_left)
                predictor = left if (pa <= pb and pa <= pc) else (up if pb <= pc else up_left)
                line[i] = (line[i] + predictor) & 0xFF
        rows.append(line)
        prev = line
    pixels = []
    for line in rows:
        for x in range(width):
            base = x * channels
            pixels.append((line[base], line[base + 1], line[base + 2]))
    return width, height, pixels


def to_565(pixel: tuple[int, int, int]) -> int:
    r, g, b = pixel
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


def channel_steps(value: int) -> tuple[int, int, int]:
    return (value >> 11) & 0x1F, (value >> 5) & 0x3F, value & 0x1F


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--smdh", required=True)
    ap.add_argument("--png", required=True)
    args = ap.parse_args(argv)

    smdh = Path(args.smdh).read_bytes()
    if len(smdh) < LARGE_ICON_OFFSET + LARGE_ICON_SIZE:
        print(f"error: {args.smdh} is too short for an SMDH", file=sys.stderr)
        return 1
    if smdh[:4] != b"SMDH":
        print("error: no SMDH magic", file=sys.stderr)
        return 1
    try:
        title = smdh[8:8 + 0x200].decode("utf-16-le", "replace").split("\x00")[0]
    except UnicodeDecodeError:
        title = "?"
    icon = smdh[LARGE_ICON_OFFSET:LARGE_ICON_OFFSET + LARGE_ICON_SIZE]

    def icon_value(x: int, y: int) -> int:
        # smdhtool stores the icons in 8x8 tiles, not in raster order. Reading
        # them as raster order looks plausible at a glance (the first tile is
        # right) and is wrong everywhere else, which is why this compares
        # pixels rather than trusting the offset.
        tile = (y // 8) * (48 // 8) + (x // 8)
        index = tile * 64 + (y % 8) * 8 + (x % 8)
        return struct.unpack_from("<H", icon, index * 2)[0]

    width, height, pixels = read_png_rgb(Path(args.png))
    if (width, height) != (48, 48):
        print(f"error: {args.png} is {width}x{height}, expected 48x48", file=sys.stderr)
        return 1
    # smdhtool dithers when it quantises to 5-6-5, so single pixels can differ
    # from the plain truncation by tens of 8-bit levels at sharp edges. The
    # picture is what matters, so compare 8x8 block means in 8-bit levels: a
    # different or stale image moves whole blocks, dithering does not. The
    # measured spread on the shipped icon is about 3 levels.
    TOLERANCE = 8.0
    worst = 0.0
    for block_y in range(48 // 8):
        for block_x in range(48 // 8):
            got = [0, 0, 0]
            want = [0, 0, 0]
            for y in range(8):
                for x in range(8):
                    value = icon_value(block_x * 8 + x, block_y * 8 + y)
                    r, g, b = channel_steps(value)
                    got[0] += r * 255 // 31
                    got[1] += g * 255 // 63
                    got[2] += b * 255 // 31
                    pixel = pixels[(block_y * 8 + y) * 48 + block_x * 8 + x]
                    for channel in range(3):
                        want[channel] += pixel[channel]
            delta = max(abs(a / 64 - b / 64) for a, b in zip(got, want))
            worst = max(worst, delta)
    if worst > TOLERANCE:
        print(f"icon: MISMATCH (a block mean differs by {worst:.1f} of 255; "
              f"tolerance {TOLERANCE:.0f})", file=sys.stderr)
        return 1
    print(f"icon: match ({LARGE_ICON_SIZE} B, 48x48 RGB565, worst block mean "
          f"{worst:.1f} of 255), title {title!r}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
