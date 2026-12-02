#!/usr/bin/env python3
"""Identify a Nintendo DS ROM dump from its header.

Reads only the 0x200-byte header plus file size, prints identity as JSON or
text, and refuses dumps whose header does not describe a plausible cartridge.
NitroFS extraction is deliberately not implemented yet (TASKS.md CTR-021):
the format parser must be validated against a real owner dump, not guessed.

    python3 tools/dqixrom.py dump.nds
    python3 tools/dqixrom.py dump.nds --json
    python3 tools/dqixrom.py dump.nds --expect-sha1 <sha1>
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from pathlib import Path

REGIONS = {"YDQE": "USA", "YDQP": "Europe", "YDQJ": "Japan", "YDQ": "unknown"}

# Hashes recorded by the recompilation projects (REFERENCES.md), used only to
# confirm the dump is a known revision. The owner's dump stays local.
KNOWN_SHA1 = {
    "ff761d349709f329c8ac4bd0023fdce21861e8a1": "DQIX Europe (YDQP)",
    "c7c3014c237900c8281289b8bc76a781969b6278": "DQIX USA (YDQE)",
    "4b219246c06343ad56cedfb183ea3bd737776eda": "DQIX Japan (YDQJ)",
}


class RomError(ValueError):
    pass


def u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def parse(data: bytes) -> dict:
    if len(data) < 0x200:
        raise RomError("file too small for a DS header")
    title = data[0:12].split(b"\x00")[0].decode("ascii", "replace").rstrip()
    raw_code = data[0x0C:0x10]
    if not all(0x20 <= byte <= 0x7E for byte in raw_code):
        raise RomError("game code is not printable ASCII")
    game_code = raw_code.decode("ascii")

    info = {
        "title": title,
        "game_code": game_code,
        "maker_code": data[0x10:0x12].decode("ascii", "replace"),
        "unit_code": data[0x12],
        "device_capacity": data[0x14],
        "arm9": {
            "rom_offset": u32(data, 0x20),
            "entry": u32(data, 0x24),
            "ram_addr": u32(data, 0x28),
            "size": u32(data, 0x2C),
        },
        "arm7": {
            "rom_offset": u32(data, 0x30),
            "entry": u32(data, 0x34),
            "ram_addr": u32(data, 0x38),
            "size": u32(data, 0x3C),
        },
        "fnt": {"offset": u32(data, 0x40), "size": u32(data, 0x44)},
        "fat": {"offset": u32(data, 0x48), "size": u32(data, 0x4C)},
        "overlay9": {"offset": u32(data, 0x50), "size": u32(data, 0x54)},
        "total_used": u32(data, 0x6C),
        "header_size": u32(data, 0x70),
        "file_size": len(data),
    }

    if info["header_size"] < 0x200 or info["header_size"] > len(data):
        raise RomError("implausible header size")
    if not 0 < info["total_used"] <= len(data):
        raise RomError("total_used exceeds file size")
    if info["arm9"]["rom_offset"] + info["arm9"]["size"] > len(data):
        raise RomError("ARM9 image outside file")
    if info["arm7"]["rom_offset"] + info["arm7"]["size"] > len(data):
        raise RomError("ARM7 image outside file")

    info["region"] = REGIONS.get(game_code, "unknown")
    info["is_dqix"] = game_code in REGIONS and game_code != "YDQ"
    return info


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom")
    parser.add_argument("--json", action="store_true")
    parser.add_argument("--expect-sha1", help="fail unless the dump matches this SHA-1")
    args = parser.parse_args(argv)

    path = Path(args.rom)
    data = path.read_bytes()
    try:
        info = parse(data)
    except RomError as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    digest = hashlib.sha1(data).hexdigest()
    info["sha1"] = digest
    info["known_revision"] = KNOWN_SHA1.get(digest)

    if args.expect_sha1 and digest != args.expect_sha1.lower():
        print(
            f"error: SHA-1 {digest} does not match expected {args.expect_sha1}",
            file=sys.stderr,
        )
        return 3

    if args.json:
        print(json.dumps(info, indent=2))
    else:
        print(f"{path.name}: {info['title']!r} {info['game_code']} ({info['region']})")
        print(f"  sha1        {digest}")
        print(f"  revision    {info['known_revision'] or 'not a hash recorded in REFERENCES.md'}")
        print(
            f"  arm9        rom 0x{info['arm9']['rom_offset']:08x} "
            f"entry 0x{info['arm9']['entry']:08x} size 0x{info['arm9']['size']:x}"
        )
        print(
            f"  arm7        rom 0x{info['arm7']['rom_offset']:08x} "
            f"entry 0x{info['arm7']['entry']:08x} size 0x{info['arm7']['size']:x}"
        )
        print(f"  total_used  0x{info['total_used']:x} of 0x{info['file_size']:x}")
    if not info["is_dqix"]:
        print("warning: not a Dragon Quest IX game code", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
