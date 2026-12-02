#!/usr/bin/env python3
"""Inventory and validate the ARM9 overlay table of a Nintendo DS ROM.

The table is referenced by the ROM header at 0x50 (offset) and 0x54 (byte
size); each entry is the standard 32-byte record:

    overlay id, RAM address, RAM size, BSS size,
    static-init start, static-init end, file id, flags

`flags` follows GBATEK: bit 24 means compressed; bits 0..23 hold the stored
file size.  This tool reads structural metadata only.  It never prints or
writes overlay contents.

    python3 tools/dqixoverlay.py dump.nds
    python3 tools/dqixoverlay.py dump.nds --json
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
from collections import Counter
from dataclasses import dataclass
from pathlib import Path

import dqixrom

ENTRY_SIZE = 32
COMPRESSED_BIT = 1 << 24
FLAG_SIZE_MASK = (1 << 24) - 1
RESERVED_FLAG_MASK = 0xFE000000


class OverlayError(ValueError):
    pass


@dataclass(frozen=True)
class OverlayEntry:
    overlay_id: int
    ram_address: int
    ram_size: int
    bss_size: int
    sinit_start: int
    sinit_end: int
    file_id: int
    flags: int
    file_start: int
    file_size: int

    @property
    def compressed(self) -> bool:
        return bool(self.flags & COMPRESSED_BIT)

    @property
    def stored_size(self) -> int:
        return self.flags & FLAG_SIZE_MASK

    @property
    def has_sinit(self) -> bool:
        return self.sinit_start != 0 or self.sinit_end != 0

    def as_dict(self) -> dict:
        return {
            "overlay_id": self.overlay_id,
            "ram_address": self.ram_address,
            "ram_size": self.ram_size,
            "bss_size": self.bss_size,
            "sinit_start": self.sinit_start,
            "sinit_end": self.sinit_end,
            "file_id": self.file_id,
            "flags": self.flags,
            "compressed": self.compressed,
            "stored_size": self.stored_size,
            "file_start": self.file_start,
            "file_size": self.file_size,
        }


@dataclass(frozen=True)
class OverlayTable:
    offset: int
    size: int
    entries: tuple[OverlayEntry, ...]
    table_sha256: str
    fingerprint: str
    fat_entries: int

    @property
    def count(self) -> int:
        return len(self.entries)

    def size_classes(self) -> dict[str, int]:
        buckets: Counter[str] = Counter()
        for entry in self.entries:
            size = entry.ram_size
            if size <= 0x20:
                key = "<=0x20"
            elif size <= 0x100:
                key = "0x21..0x100"
            elif size <= 0x1000:
                key = "0x101..0x1000"
            elif size <= 0x10000:
                key = "0x1001..0x10000"
            else:
                key = ">0x10000"
            buckets[key] += 1
        return dict(sorted(buckets.items()))


def _u32(data: bytes, offset: int) -> int:
    return struct.unpack_from("<I", data, offset)[0]


def _check_region(rom: bytes, offset: int, size: int, what: str) -> None:
    if offset < 0 or size < 0 or offset + size > len(rom):
        raise OverlayError(
            f"{what} outside the ROM (offset 0x{offset:x}, size 0x{size:x})"
        )


def _fingerprint(entries: tuple[OverlayEntry, ...]) -> str:
    """Hash structural fields, not overlay bytes."""
    digest = hashlib.sha256()
    for entry in sorted(entries, key=lambda item: item.overlay_id):
        digest.update(
            (
                f"{entry.overlay_id:08x}\t{entry.ram_address:08x}\t"
                f"{entry.ram_size:08x}\t{entry.bss_size:08x}\t"
                f"{entry.sinit_start:08x}\t{entry.sinit_end:08x}\t"
                f"{entry.file_id:08x}\t{entry.flags:08x}\t"
                f"{entry.file_start:08x}\t{entry.file_size:08x}\n"
            ).encode("ascii")
        )
    return digest.hexdigest()


def parse(rom: bytes, info: dict | None = None) -> OverlayTable:
    if len(rom) < 0x200:
        raise OverlayError("file too small for a DS header")
    info = info or dqixrom.parse(rom)

    table_offset = int(info["overlay9"]["offset"])
    table_size = int(info["overlay9"]["size"])
    fat_offset = int(info["fat"]["offset"])
    fat_size = int(info["fat"]["size"])

    if table_offset < 0x200:
        raise OverlayError("overlay table starts inside the ROM header")
    if table_size == 0 or table_size % ENTRY_SIZE:
        raise OverlayError("overlay table size is not a non-zero multiple of 32")
    _check_region(rom, table_offset, table_size, "overlay table")

    if fat_size == 0 or fat_size % 8:
        raise OverlayError("FAT size is not a non-zero multiple of 8")
    _check_region(rom, fat_offset, fat_size, "FAT")
    fat_count = fat_size // 8

    entries: list[OverlayEntry] = []
    seen_ids: dict[int, int] = {}
    sinit_ranges: list[tuple[int, int, int]] = []

    for index in range(table_size // ENTRY_SIZE):
        base = table_offset + index * ENTRY_SIZE
        (
            overlay_id,
            ram_address,
            ram_size,
            bss_size,
            sinit_start,
            sinit_end,
            file_id,
            flags,
        ) = struct.unpack_from("<8I", rom, base)

        if overlay_id in seen_ids:
            raise OverlayError(
                f"duplicate overlay id {overlay_id} at entries "
                f"{seen_ids[overlay_id]} and {index}"
            )
        seen_ids[overlay_id] = index

        if ram_size == 0:
            raise OverlayError(f"overlay {overlay_id}: RAM size is zero")
        if ram_address % 4 or ram_size % 4 or bss_size % 4:
            raise OverlayError(f"overlay {overlay_id}: unaligned RAM/BSS range")
        ram_end = ram_address + ram_size
        total_end = ram_end + bss_size
        if ram_end < ram_address or total_end < ram_end or total_end > 0x100000000:
            raise OverlayError(f"overlay {overlay_id}: RAM+BSS range overflows")

        if flags & RESERVED_FLAG_MASK:
            raise OverlayError(f"overlay {overlay_id}: reserved flag bits set")
        stored_size = flags & FLAG_SIZE_MASK
        if stored_size == 0:
            raise OverlayError(f"overlay {overlay_id}: stored size is zero")

        if file_id >= fat_count:
            raise OverlayError(
                f"overlay {overlay_id}: file id {file_id} has no FAT entry"
            )
        file_start = _u32(rom, fat_offset + file_id * 8)
        file_end = _u32(rom, fat_offset + file_id * 8 + 4)
        if file_start > file_end or file_end > len(rom):
            raise OverlayError(
                f"overlay {overlay_id}: FAT extent outside the ROM "
                f"(0x{file_start:x}..0x{file_end:x})"
            )
        file_size = file_end - file_start
        if file_size == 0:
            raise OverlayError(f"overlay {overlay_id}: FAT extent is empty")
        if stored_size != file_size:
            raise OverlayError(
                f"overlay {overlay_id}: flags stored size 0x{stored_size:x} "
                f"does not match FAT size 0x{file_size:x}"
            )

        if sinit_start == 0 and sinit_end == 0:
            pass
        elif sinit_start == 0 or sinit_end == 0:
            raise OverlayError(
                f"overlay {overlay_id}: only one SInit endpoint is zero"
            )
        elif sinit_start >= sinit_end:
            raise OverlayError(
                f"overlay {overlay_id}: SInit range is empty or inverted"
            )
        elif sinit_start < ram_address or sinit_end > ram_end:
            raise OverlayError(
                f"overlay {overlay_id}: SInit range outside the RAM image"
            )
        elif (sinit_end - sinit_start) % 4:
            raise OverlayError(
                f"overlay {overlay_id}: SInit range is not word-aligned"
            )
        else:
            for other_start, other_end, other_id in sinit_ranges:
                if max(sinit_start, other_start) < min(sinit_end, other_end):
                    raise OverlayError(
                        f"overlay {overlay_id}: SInit range overlaps "
                        f"overlay {other_id}"
                    )
            sinit_ranges.append((sinit_start, sinit_end, overlay_id))

        entries.append(
            OverlayEntry(
                overlay_id=overlay_id,
                ram_address=ram_address,
                ram_size=ram_size,
                bss_size=bss_size,
                sinit_start=sinit_start,
                sinit_end=sinit_end,
                file_id=file_id,
                flags=flags,
                file_start=file_start,
                file_size=file_size,
            )
        )

    raw = rom[table_offset:table_offset + table_size]
    return OverlayTable(
        offset=table_offset,
        size=table_size,
        entries=tuple(sorted(entries, key=lambda item: item.overlay_id)),
        table_sha256=hashlib.sha256(raw).hexdigest(),
        fingerprint=_fingerprint(tuple(entries)),
        fat_entries=fat_count,
    )


def format_summary(path: Path, info: dict, table: OverlayTable) -> str:
    ram = sum(entry.ram_size for entry in table.entries)
    bss = sum(entry.bss_size for entry in table.entries)
    compressed = sum(1 for entry in table.entries if entry.compressed)
    ids = [entry.overlay_id for entry in table.entries]
    lines = [
        f"{path.name}: {info['title']!r} {info['game_code']} ({info['region']})",
        f"  sha1          {info.get('sha1', '?')}",
        f"  overlay table 0x{table.offset:08x} size 0x{table.size:x} "
        f"entries {table.count}",
        f"  table sha256  {table.table_sha256}",
        f"  fingerprint   {table.fingerprint}",
        f"  fat           {table.fat_entries} entries",
        f"  compressed    {compressed}/{table.count}",
        f"  ids           {min(ids) if ids else '-'}..{max(ids) if ids else '-'}",
        f"  ram+bss       ram 0x{ram:x}, bss 0x{bss:x}",
        "  size classes  " + ", ".join(
            f"{key} {count}" for key, count in table.size_classes().items()
        ),
    ]
    if table.count == 35:
        tiny = [entry.overlay_id for entry in table.entries if entry.ram_size == 0x20]
        lines.append(
            f"  count note    {table.count} entries; "
            f"{table.count - len(tiny)} have RAM size > 0x20; "
            f"the 0x20-byte entries are {tiny or 'none'}"
        )
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    path = Path(args.rom)
    rom = path.read_bytes()
    try:
        info = dqixrom.parse(rom)
        info["sha1"] = hashlib.sha1(rom).hexdigest()
        table = parse(rom, info)
    except (dqixrom.RomError, OverlayError) as exc:
        print(f"error: {exc}", file=sys.stderr)
        return 2

    if args.json:
        print(json.dumps(
            {
                "rom": {
                    "sha1": info["sha1"],
                    "game_code": info["game_code"],
                    "region": info["region"],
                },
                "overlay_table": {
                    "offset": table.offset,
                    "size": table.size,
                    "count": table.count,
                    "sha256": table.table_sha256,
                    "fingerprint": table.fingerprint,
                    "fat_entries": table.fat_entries,
                },
                "size_classes": table.size_classes(),
                "entries": [entry.as_dict() for entry in table.entries],
            },
            indent=2,
        ))
    else:
        print(format_summary(path, info, table))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
