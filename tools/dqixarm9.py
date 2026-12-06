#!/usr/bin/env python3
"""Read the ARM9 header fields and the uncompressed ARM9 image of a dump.

The CTR-016 gate pins its input by SHA-1, and this project's dump stores
its ARM9 uncompressed after the header's offset, so the tool reads exactly
that region and reports offsets, sizes and SHA-1 digests only. A stream that
starts like a compressed BLZ image is refused: no BLZ image has been
needed or exercised on this dump, so no decoder is carried here.

The optional ITCM slice is a second image bank the loader autoloads; it is
written only when an explicit `--itcm-offset` and `--itcm-size` are given,
because that offset is per-image data, never a constant.

Only sizes, offsets and SHA-1 digests are printed: no game bytes are printed
or uploaded.

Usage:
    python3 tools/dqixarm9.py --rom <dump.nds> --out build/tmp
    python3 tools/dqixarm9.py --rom <dump.nds> --verify-only
    python3 tools/dqixarm9.py --rom <dump.nds> --verify-only \
        --expect-sha1 <sha1>
"""

from __future__ import annotations

import argparse
import hashlib
import struct
import sys
from pathlib import Path

HEADER_BYTES = 0x1000
ARM9_OFFSET = 0x20
ARM9_ENTRY = 0x24
ARM9_LOAD = 0x28
ARM9_SIZE = 0x2C
BLZ_TYPE = 0x10


class Arm9Error(ValueError):
    """The dump or the header cannot be read safely."""


def _u32(data: bytes, offset: int) -> int:
    if offset < 0 or offset + 4 > len(data):
        raise Arm9Error(f"cannot read a word at offset {offset:#x}")
    return struct.unpack_from("<I", data, offset)[0]


def looks_compressed(payload: bytes) -> bool:
    """True when the region starts like a BLZ (type 0x10) stream."""

    return (
        len(payload) >= 8
        and payload[0] >= 0x10
        and _u32(payload, 4) == BLZ_TYPE
    )


def read_arm9(rom: bytes) -> tuple[bytes, dict[str, int]]:
    """Return the uncompressed ARM9 image and the header fields it used."""

    if len(rom) < HEADER_BYTES:
        raise Arm9Error("the dump is shorter than its header")
    offset = _u32(rom, ARM9_OFFSET) & 0x00FFFFFF
    fields = {
        "offset": offset,
        "entry": _u32(rom, ARM9_ENTRY),
        "load": _u32(rom, ARM9_LOAD),
        "size": _u32(rom, ARM9_SIZE),
    }
    if fields["entry"] & 3:
        raise Arm9Error(f"the entry {fields['entry']:#x} is not 4-byte aligned")
    if offset < HEADER_BYTES or offset >= len(rom):
        raise Arm9Error(f"the ARM9 offset {offset:#x} is outside the dump")
    size = fields["size"]
    if not 0 < size <= len(rom) - offset:
        raise Arm9Error(
            f"the header's ARM9 size {size:#x} is outside the dump"
        )
    image = rom[offset:offset + size]
    if looks_compressed(image):
        raise Arm9Error(
            "the ARM9 is stored compressed (BLZ), which this tool does not "
            "decode; the gate's pinned image is stored uncompressed"
        )
    return image, fields


def slice_itcm(image: bytes, offset: int, size: int) -> bytes:
    if size <= 0 or offset < 0 or offset + size > len(image):
        raise Arm9Error(
            f"the ITCM span {offset:#x}+{size:#x} is outside the image"
        )
    return image[offset:offset + size]


def verify(digest: str, expected: str, label: str) -> bool:
    ok = digest.lower() == expected.lower()
    print(f"{label}: sha1 {digest} "
          f"{'ok' if ok else 'MISMATCH, expected ' + expected}")
    return ok


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--rom", type=Path, required=True)
    parser.add_argument("--out", type=Path, default=Path("build/tmp"))
    parser.add_argument("--name", default="arm9.bin")
    parser.add_argument(
        "--itcm",
        action="store_true",
        help="also write the ITCM slice (requires --itcm-offset/-size)",
    )
    parser.add_argument("--itcm-offset", type=lambda text: int(text, 0))
    parser.add_argument("--itcm-size", type=lambda text: int(text, 0))
    parser.add_argument("--itcm-name", default="itcm.bin")
    parser.add_argument(
        "--expect-sha1",
        help="fail unless the image hashes to this SHA-1",
    )
    parser.add_argument(
        "--verify-only",
        action="store_true",
        help="do not write the image, only report and check the digest",
    )
    args = parser.parse_args(argv)
    if args.itcm and (args.itcm_offset is None or args.itcm_size is None):
        parser.error("--itcm needs both --itcm-offset and --itcm-size")

    try:
        rom = args.rom.read_bytes()
    except OSError as exc:
        print(f"error: cannot read {args.rom}: {exc}", file=sys.stderr)
        return 1
    try:
        image, fields = read_arm9(rom)
        itcm = None
        if args.itcm:
            itcm = slice_itcm(image, args.itcm_offset, args.itcm_size)
    except Arm9Error as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 1

    print(f"rom: {len(rom)} bytes")
    print(f"arm9: offset {fields['offset']:#x} entry {fields['entry']:#x} "
          f"load {fields['load']:#x} size {fields['size']:#x}")
    print(f"arm9: image {len(image)} bytes")
    digest = hashlib.sha1(image).hexdigest()
    if args.expect_sha1 is None:
        print(f"arm9: sha1 {digest}")
        ok = True
    else:
        ok = verify(digest, args.expect_sha1, "arm9")
    if itcm is not None:
        print(f"itcm: offset {args.itcm_offset:#x} size {len(itcm)} bytes")
        print(f"itcm: sha1 {hashlib.sha1(itcm).hexdigest()}")

    if not args.verify_only:
        args.out.mkdir(parents=True, exist_ok=True)
        (args.out / args.name).write_bytes(image)
        print(f"wrote {args.out / args.name}")
        if itcm is not None:
            (args.out / args.itcm_name).write_bytes(itcm)
            print(f"wrote {args.out / args.itcm_name}")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
