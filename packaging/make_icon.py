#!/usr/bin/env python3
"""Stage the application icon for the SMDH (and therefore the .3dsx and .cia).

The artwork lives in `packaging/icon/icon.png` (48x48, RGBA). This script copies
it to the requested path so the packaging scripts and the Makefile's `APP_ICON`
depend on one file, and fails loudly if the size is wrong instead of letting
smdhtool embed a stretched or rejected image (CTR-269).

Usage: python packaging/make_icon.py [output.png]
"""
from __future__ import annotations

import shutil
import struct
import sys
from pathlib import Path

SIZE = 48
SOURCE = Path(__file__).resolve().parent / "icon" / "icon.png"


def png_header(path: Path) -> tuple[int, int, int, int]:
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n" or data[12:16] != b"IHDR":
        raise SystemExit(f"error: {path} is not a PNG")
    width, height = struct.unpack(">II", data[16:24])
    depth, colour = data[24], data[25]
    return width, height, depth, colour


def main(argv: list[str]) -> int:
    out = Path(argv[1] if len(argv) > 1 else "dqix3ds-icon.png")
    if not SOURCE.is_file():
        raise SystemExit(f"error: missing icon {SOURCE}")
    width, height, depth, colour = png_header(SOURCE)
    if (width, height) != (SIZE, SIZE):
        raise SystemExit(
            f"error: {SOURCE} is {width}x{height}; the SMDH icon must be {SIZE}x{SIZE}")
    # smdhtool only loads 8-bit RGB PNGs; an RGBA file fails with
    # "Could not load PNG" (CTR-269), so refuse it here with the reason.
    if depth != 8 or colour not in (2, 3):
        raise SystemExit(
            f"error: {SOURCE} is bit depth {depth}, colour type {colour}; "
            "save it as 8-bit RGB (no alpha)")
    out.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(SOURCE, out)
    print(f"wrote {out} ({out.stat().st_size} bytes, {width}x{height})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
